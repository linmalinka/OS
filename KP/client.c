#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <time.h>

static volatile sig_atomic_t stopping;

static void stop_client(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int64_t monotonic_seconds(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) == -1)
        return -1;
    return time.tv_sec;
}

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3 || !token_valid(argv[1])) {
        output(2, "Usage: ./client LOGIN [IPC_DIRECTORY]\n"
                  "LOGIN: 1..31 letters, digits, underscore or hyphen\n");
        return 1;
    }
    const char *directory = argc == 3 ? argv[2] : "./game-ipc";
    struct stat st;
    if (lstat(directory, &st) == -1 || !S_ISDIR(st.st_mode) ||
        st.st_uid != getuid() || (st.st_mode & 0077) != 0) {
        output(2, "Server directory must exist and be private to your user\n");
        return 1;
    }
    Packet request = {.magic = MAGIC, .type = CONNECT, .pid = getpid()};
    if (random_bytes(&request.nonce, sizeof(request.nonce)) == -1) {
        report("session nonce");
        return 1;
    }
    if (!request.nonce)
        request.nonce = 1;
    memcpy(request.text, argv[1], strlen(argv[1]) + 1);
    char name[TEXT_SIZE], own_path[PATH_SIZE], server_path[PATH_SIZE];
    client_name(name, request.pid, request.nonce);
    if (path_join(own_path, directory, name) == -1 ||
        path_join(server_path, directory, "requests") == -1) {
        report("FIFO path");
        return 1;
    }
    if (mkfifo(own_path, 0600) == -1) {
        report("mkfifo client");
        return 1;
    }
    int receive_fd = open(own_path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    int send_fd = open(server_path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    int status = 1;
    if (receive_fd == -1 || send_fd == -1 || !safe_fifo(send_fd)) {
        output(2, "Cannot open server/client FIFO\n");
        goto cleanup;
    }
    struct sigaction action = {.sa_handler = stop_client};
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) == -1 ||
        sigaction(SIGTERM, &action, NULL) == -1 ||
        signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        report("signal setup");
        goto cleanup;
    }
    if (send_packet(send_fd, &request) == -1) {
        report("connect");
        goto cleanup;
    }
    int64_t began = monotonic_seconds();
    if (began == -1) {
        report("clock_gettime");
        goto cleanup;
    }
    int welcomed = 0;
    int input_done = 0;
    int64_t closing_started = 0;
    int64_t server = 0;
    char line[TEXT_SIZE];
    size_t line_used = 0;
    int overflow = 0;
    Packet reply;
    size_t received = 0;
    status = 0;
    while (!stopping) {
        struct pollfd fds[2] = {
            {.fd = receive_fd, .events = POLLIN},
            {.fd = welcomed && !input_done ? STDIN_FILENO : -1, .events = POLLIN}
        };
        int n = poll(fds, 2, 200);
        if (n == -1 && errno == EINTR)
            continue;
        if (n == -1) {
            report("poll");
            status = 1;
            break;
        }
        if (fds[0].revents & POLLIN) {
            ssize_t size = read(receive_fd, (char *)&reply + received,
                                sizeof(reply) - received);
            if (size > 0) {
                received += (size_t)size;
                if (received == sizeof(reply)) {
                    received = 0;
                    if (reply.magic != MAGIC || reply.nonce != request.nonce ||
                        reply.pid != request.pid || !memchr(reply.text, '\0', TEXT_SIZE)) {
                        output(2, "Invalid server packet\n");
                        status = 1;
                        break;
                    }
                    output(1, reply.text);
                    output(1, "\n");
                    if (reply.type == SERVER_STOP) {
                        status = welcomed ? 0 : 1;
                        break;
                    }
                    if (reply.type == WELCOME && reply.server > 1 &&
                        reply.server <= INT_MAX) {
                        server = reply.server;
                        welcomed = 1;
                    }
                }
            } else if (size == -1 && errno != EAGAIN && errno != EINTR) {
                report("read server");
                status = 1;
                break;
            }
        }
        if (welcomed && (fds[1].revents & (POLLIN | POLLHUP))) {
            char input[256];
            ssize_t size = read(0, input, sizeof(input));
            if (size < 0 && errno == EINTR)
                continue;
            if (size < 0) {
                report("stdin");
                status = 1;
                break;
            }
            if (!size) {
                if (line_used || overflow)
                    output(2, "Incomplete final command discarded; use a newline\n");
                request.type = COMMAND;
                memcpy(request.text, "quit", 5);
                if (send_packet(send_fd, &request) == -1) {
                    report("send quit");
                    status = 1;
                    break;
                }
                input_done = 1;
                closing_started = monotonic_seconds();
            }
            for (ssize_t i = 0; i < size; ++i) {
                if (input[i] == '\n') {
                    if (overflow) {
                        output(2, "Command too long\n");
                    } else if (line_used) {
                        line[line_used] = '\0';
                        request.type = COMMAND;
                        memset(request.text, 0, sizeof(request.text));
                        memcpy(request.text, line, line_used + 1);
                        if (send_packet(send_fd, &request) == -1) {
                            report("send command");
                            status = 1;
                            stopping = 1;
                            break;
                        }
                        if (!strcmp(line, "quit")) {
                            input_done = 1;
                            closing_started = monotonic_seconds();
                            break;
                        }
                    }
                    line_used = 0;
                    overflow = 0;
                } else if (line_used + 1 < sizeof(line)) {
                    line[line_used++] = input[i];
                } else {
                    overflow = 1;
                }
            }
        }
        int64_t current = monotonic_seconds();
        if (current == -1) {
            report("clock_gettime");
            status = 1;
            break;
        }
        if ((input_done && current - closing_started >= 5) ||
            (!welcomed && current - began >= 5) ||
            (welcomed && kill((pid_t)server, 0) == -1 && errno == ESRCH)) {
            output(2, "Server unavailable\n");
            status = 1;
            break;
        }
    }
    request.type = COMMAND;
    memcpy(request.text, "quit", 5);
    /* Best effort on EOF, Ctrl+C or after a server shutdown. */
    send_packet(send_fd, &request);

cleanup:
    if (send_fd != -1 && close(send_fd) == -1) {
        report("close server FIFO");
        status = 1;
    }
    if (receive_fd != -1 && close(receive_fd) == -1) {
        report("close client FIFO");
        status = 1;
    }
    if (unlink(own_path) == -1 && errno != ENOENT) {
        report("unlink client FIFO");
        status = 1;
    }
    return status;
}
