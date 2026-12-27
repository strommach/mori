#include "pipe.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

bool mori_pipe_run(const char *cmd, Str8 stdin_data,
                   StrBuf *stdout_out, StrBuf *stderr_out,
                   int *out_exit_code) {
    if (stdout_out) sb_clear(stdout_out);
    if (stderr_out) sb_clear(stderr_out);
    if (out_exit_code) *out_exit_code = -1;
    if (!cmd || !cmd[0]) return false;

    int in_pipe[2]  = { -1, -1 };
    int out_pipe[2] = { -1, -1 };
    int err_pipe[2] = { -1, -1 };

    if (pipe(in_pipe) < 0) return false;
    if (pipe(out_pipe) < 0) {
        close(in_pipe[0]); close(in_pipe[1]);
        return false;
    }
    if (pipe(err_pipe) < 0) {
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        return false;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(in_pipe[0]);  close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);
        return false;
    }

    if (pid == 0) {
        /* Child process */
        (void)dup2(in_pipe[0], STDIN_FILENO);
        (void)dup2(out_pipe[1], STDOUT_FILENO);
        (void)dup2(err_pipe[1], STDERR_FILENO);

        close(in_pipe[0]);  close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);

        const char *shell = getenv("SHELL");
        if (!shell || !shell[0]) shell = "/bin/sh";
        execl(shell, shell, "-c", cmd, (char *)NULL);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }

    /* Parent process */
    close(in_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[1]);

    int wfd = in_pipe[1];
    int ofd = out_pipe[0];
    int efd = err_pipe[0];

    set_nonblock(wfd);
    set_nonblock(ofd);
    set_nonblock(efd);

    /* Ignore SIGPIPE in case child exits before reading all stdin. */
    void (*prev_sigpipe)(int) = signal(SIGPIPE, SIG_IGN);

    size_t written = 0;
    if (stdin_data.len == 0) {
        close(wfd);
        wfd = -1;
    }

    const size_t max_capture = 8 * 1024 * 1024;
    char buf[8192];

    while (wfd >= 0 || ofd >= 0 || efd >= 0) {
        struct pollfd fds[3];
        nfds_t nfds = 0;
        int wi = -1, oi = -1, ei = -1;

        if (wfd >= 0) { wi = (int)nfds; fds[nfds++] = (struct pollfd){ .fd = wfd, .events = POLLOUT }; }
        if (ofd >= 0) { oi = (int)nfds; fds[nfds++] = (struct pollfd){ .fd = ofd, .events = POLLIN  }; }
        if (efd >= 0) { ei = (int)nfds; fds[nfds++] = (struct pollfd){ .fd = efd, .events = POLLIN  }; }

        int rc = poll(fds, nfds, 5000);
        if (rc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (rc == 0) {
            /* Keep waiting while child runs; loop continues cleanly. */
            continue;
        }

        if (wi >= 0 && (fds[wi].revents & (POLLOUT | POLLERR | POLLHUP))) {
            ssize_t w = write(wfd, stdin_data.data + written, stdin_data.len - written);
            if (w > 0) {
                written += (size_t)w;
                if (written >= stdin_data.len) {
                    close(wfd);
                    wfd = -1;
                }
            } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                close(wfd);
                wfd = -1;
            }
        }

        if (oi >= 0 && (fds[oi].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t r = read(ofd, buf, sizeof(buf));
            if (r > 0) {
                if (stdout_out && stdout_out->len < max_capture) {
                    sb_push_bytes(stdout_out, buf, (size_t)r);
                }
            } else if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                close(ofd);
                ofd = -1;
            }
        }

        if (ei >= 0 && (fds[ei].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t r = read(efd, buf, sizeof(buf));
            if (r > 0) {
                if (stderr_out && stderr_out->len < max_capture) {
                    sb_push_bytes(stderr_out, buf, (size_t)r);
                }
            } else if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                close(efd);
                efd = -1;
            }
        }
    }

    if (wfd >= 0) close(wfd);
    if (ofd >= 0) close(ofd);
    if (efd >= 0) close(efd);

    signal(SIGPIPE, prev_sigpipe);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (out_exit_code) {
        if (WIFEXITED(status)) *out_exit_code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) *out_exit_code = 128 + WTERMSIG(status);
        else *out_exit_code = 1;
    }
    return true;
}
