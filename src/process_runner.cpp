#include "podman_appimage_builder/process_runner.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sstream>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace podman_appimage_builder {

std::string format_command(const std::vector<std::string>& argv) {
    std::ostringstream oss;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i > 0) oss << ' ';
        const std::string& arg = argv[i];
        bool needs_quote = arg.find_first_of(" \t\n\"'") != std::string::npos;
        if (needs_quote) {
            oss << '"' << arg << '"';
        } else {
            oss << arg;
        }
    }
    return oss.str();
}

ProcessResult run_process_streaming(
    const std::vector<std::string>& argv,
    const std::string& working_dir,
    const std::atomic<bool>& cancel_flag,
    const std::function<void(const std::string& chunk)>& on_output) {

    ProcessResult result;
    if (argv.empty()) {
        result.error_message = "Empty command";
        return result;
    }

    int pipe_fd[2];
    if (pipe(pipe_fd) != 0) {
        result.error_message = std::string("pipe() failed: ") + std::strerror(errno);
        return result;
    }

    pid_t pid = fork();
    if (pid < 0) {
        result.error_message = std::string("fork() failed: ") + std::strerror(errno);
        close(pipe_fd[0]);
        close(pipe_fd[1]);
        return result;
    }

    if (pid == 0) {
        // Child process: create a new process group so cancel kills child tree cleanly.
        setpgid(0, 0);
        if (!working_dir.empty()) {
            if (chdir(working_dir.c_str()) != 0) {
                const char* msg = "Failed to change working directory\n";
                (void)write(STDERR_FILENO, msg, std::strlen(msg));
                _exit(126);
            }
        }
        dup2(pipe_fd[1], STDOUT_FILENO);
        dup2(pipe_fd[1], STDERR_FILENO);
        close(pipe_fd[0]);
        close(pipe_fd[1]);

        std::vector<char*> c_args;
        c_args.reserve(argv.size() + 1);
        for (const auto& s : argv) {
            c_args.push_back(const_cast<char*>(s.c_str()));
        }
        c_args.push_back(nullptr);

        execvp(c_args[0], c_args.data());
        std::string err = std::string("execvp failed for ") + c_args[0] + ": " + std::strerror(errno) + "\n";
        (void)write(STDERR_FILENO, err.c_str(), err.size());
        _exit(127);
    }

    // Parent process
    close(pipe_fd[1]);
    int flags = fcntl(pipe_fd[0], F_GETFL, 0);
    if (flags >= 0) {
        fcntl(pipe_fd[0], F_SETFL, flags | O_NONBLOCK);
    }

    char buf[4096];
    bool sent_term = false;
    bool eof = false;

    while (!eof) {
        if (cancel_flag.load() && !sent_term) {
            sent_term = true;
            result.cancelled = true;
            kill(-pid, SIGTERM);
        }

        struct pollfd pfd{};
        pfd.fd = pipe_fd[0];
        pfd.events = POLLIN;
        int rc = poll(&pfd, 1, 100);
        if (rc > 0) {
            while (true) {
                ssize_t n = read(pipe_fd[0], buf, sizeof(buf));
                if (n > 0) {
                    if (on_output) {
                        on_output(std::string(buf, static_cast<std::size_t>(n)));
                    }
                } else if (n == 0) {
                    eof = true;
                    break;
                } else {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    if (errno == EINTR) {
                        continue;
                    }
                    eof = true;
                    break;
                }
            }
        } else if (rc == 0) {
            int status = 0;
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) {
                // Drain remaining bytes before exiting loop
                while (true) {
                    ssize_t n = read(pipe_fd[0], buf, sizeof(buf));
                    if (n > 0) {
                        if (on_output) on_output(std::string(buf, static_cast<std::size_t>(n)));
                    } else {
                        break;
                    }
                }
                if (WIFEXITED(status)) {
                    result.exit_code = WEXITSTATUS(status);
                } else if (WIFSIGNALED(status)) {
                    result.exit_code = 128 + WTERMSIG(status);
                }
                close(pipe_fd[0]);
                return result;
            }
        } else if (errno != EINTR) {
            break;
        }
    }

    close(pipe_fd[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.exit_code = 128 + WTERMSIG(status);
    }
    return result;
}

} // namespace podman_appimage_builder
