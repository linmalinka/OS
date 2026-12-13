#ifndef COMMON_H
#define COMMON_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define MAX_CLIENTS 64
#define MAX_GAMES 16
#define MAX_PLAYERS 16
#define WORD_LENGTH 5
#define MAX_WORDS 4096
#define TEXT_SIZE 256
#define NAME_SIZE 32
#define PATH_SIZE 512
#define MAGIC 0x4f534737U

enum { CONNECT = 1, COMMAND, WELCOME, EVENT, SERVER_STOP };

typedef struct {
    uint32_t magic;
    uint32_t type;
    int64_t pid;
    uint64_t nonce;
    int64_t server;
    char text[TEXT_SIZE];
} Packet;

_Static_assert(sizeof(Packet) <= 512, "Packet must fit POSIX minimum PIPE_BUF");

typedef struct {
    char text[TEXT_SIZE];
    size_t used;
} Buffer;

static inline void append(Buffer *b, const char *s)
{
    size_t n = strlen(s);
    if (n >= sizeof(b->text) - b->used)
        n = sizeof(b->text) - b->used - 1;
    memcpy(b->text + b->used, s, n);
    b->used += n;
    b->text[b->used] = '\0';
}

static inline void append_number(Buffer *b, uint64_t value)
{
    char digits[32], *p = digits + sizeof(digits) - 1;
    *p = '\0';
    do {
        *--p = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    append(b, p);
}

static inline int output(int fd, const char *s)
{
    size_t n = strlen(s);
    while (n) {
        ssize_t size = write(fd, s, n);
        if (size < 0 && errno == EINTR)
            continue;
        if (size <= 0)
            return -1;
        s += size;
        n -= (size_t)size;
    }
    return 0;
}

static inline void report(const char *operation)
{
    int saved = errno;
    output(2, operation);
    output(2, ": ");
    output(2, strerror(saved));
    output(2, "\n");
}

static inline int path_join(char *out, const char *directory, const char *name)
{
    size_t a = strlen(directory), b = strlen(name);
    if (a + b + 2 > PATH_SIZE) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(out, directory, a);
    out[a] = '/';
    memcpy(out + a + 1, name, b + 1);
    return 0;
}

static inline void client_name(char *name, int64_t pid, uint64_t nonce)
{
    Buffer b = {0};
    append(&b, "client-");
    append_number(&b, (uint64_t)pid);
    append(&b, "-");
    append_number(&b, nonce);
    memcpy(name, b.text, b.used + 1);
}

static inline int random_bytes(void *out, size_t size)
{
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd == -1)
        return -1;
    char *p = out;
    while (size) {
        ssize_t n = read(fd, p, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            int saved = n == 0 ? EIO : errno;
            close(fd);
            errno = saved;
            return -1;
        }
        p += n;
        size -= (size_t)n;
    }
    return close(fd);
}

static inline int send_packet(int fd, const Packet *packet)
{
    ssize_t n;
    do {
        n = write(fd, packet, sizeof(*packet));
    } while (n < 0 && errno == EINTR);
    if (n == (ssize_t)sizeof(*packet))
        return 0;
    if (n >= 0)
        errno = EIO;
    return -1;
}

static inline int token_valid(const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= NAME_SIZE)
        return 0;
    for (size_t i = 0; i < n; ++i)
        if (!(s[i] >= 'a' && s[i] <= 'z') &&
            !(s[i] >= 'A' && s[i] <= 'Z') &&
            !(s[i] >= '0' && s[i] <= '9') && s[i] != '_' && s[i] != '-')
            return 0;
    return 1;
}

static inline int word_valid(const char *s)
{
    if (strlen(s) != WORD_LENGTH)
        return 0;
    for (size_t i = 0; i < WORD_LENGTH; ++i)
        if (s[i] < 'a' || s[i] > 'z')
            return 0;
    return 1;
}

static inline int tokenize(char *s, char **args, int capacity)
{
    int n = 0;
    char *save;
    char *p = strtok_r(s, " \t\r", &save);
    while (p && n < capacity) {
        args[n++] = p;
        p = strtok_r(NULL, " \t\r", &save);
    }
    return p ? -1 : n;
}

static inline int safe_fifo(int fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode) && st.st_uid == getuid();
}
#endif
