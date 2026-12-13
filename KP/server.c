#define _POSIX_C_SOURCE 200809L
#include "common.h"

typedef struct {
    int fd;
    int dead;
    int game;
    int64_t pid;
    uint64_t nonce;
    char name[NAME_SIZE];
    char path[PATH_SIZE];
} Client;

typedef struct {
    int used;
    int started;
    int capacity;
    char name[NAME_SIZE];
    char secret[WORD_LENGTH + 1];
} Game;

static Client clients[MAX_CLIENTS];
static Game games[MAX_GAMES];
static char words[MAX_WORDS][WORD_LENGTH + 1];
static size_t word_count;
static volatile sig_atomic_t stopping;

static void stop_server(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int load_words(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd == -1)
        return -1;
    char word[WORD_LENGTH + 2];
    size_t used = 0;
    int invalid = 0;
    for (;;) {
        char c;
        ssize_t n = read(fd, &c, 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            close(fd);
            return -1;
        }
        if (!n || c == '\n') {
            if (used && word[used - 1] == '\r')
                --used;
            word[used] = '\0';
            if (used) {
                if (!word_valid(word) || word_count == MAX_WORDS) {
                    invalid = 1;
                    break;
                }
                memcpy(words[word_count++], word, WORD_LENGTH + 1);
            }
            used = 0;
            if (!n)
                break;
        } else if (used + 1 < sizeof(word)) {
            word[used++] = c;
        } else {
            invalid = 1;
            break;
        }
    }
    int result = close(fd);
    if (invalid || !word_count) {
        errno = EINVAL;
        return -1;
    }
    return result;
}

static void tell(int index, const char *s, int type)
{
    Client *c = &clients[index];
    if (c->fd == -1 || c->dead)
        return;
    Packet reply = {.magic = MAGIC, .type = (uint32_t)type,
                    .pid = c->pid, .nonce = c->nonce, .server = getpid()};
    memcpy(reply.text, s, strlen(s) + 1);
    if (send_packet(c->fd, &reply) == -1)
        c->dead = 1;
}

static int members(int game)
{
    int count = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i)
        if (clients[i].fd != -1 && clients[i].game == game)
            ++count;
    return count;
}

static void broadcast(int game, const char *s)
{
    for (int i = 0; i < MAX_CLIENTS; ++i)
        if (clients[i].fd != -1 && clients[i].game == game)
            tell(i, s, EVENT);
}

static void leave_game(int index)
{
    int game = clients[index].game;
    if (game == -1)
        return;
    clients[index].game = -1;
    if (!members(game)) {
        games[game] = (Game){0};
        return;
    }
    Buffer b = {0};
    append(&b, "LEFT ");
    append(&b, clients[index].name);
    append(&b, games[game].started ? "; game continues" : "; waiting for players");
    broadcast(game, b.text);
}

static void remove_client(int index)
{
    Client *c = &clients[index];
    leave_game(index);
    if (close(c->fd) == -1)
        report("close client FIFO");
    if (unlink(c->path) == -1 && errno != ENOENT)
        report("unlink client FIFO");
    *c = (Client){.fd = -1, .game = -1};
}

static void join_game(int index, int game)
{
    clients[index].game = game;
    Buffer b = {0};
    append(&b, "JOINED ");
    append(&b, games[game].name);
    append(&b, " players=");
    append_number(&b, (uint64_t)members(game));
    append(&b, "/");
    append_number(&b, (uint64_t)games[game].capacity);
    broadcast(game, b.text);
    if (members(game) == games[game].capacity) {
        games[game].started = 1;
        broadcast(game, "START: guess a five-letter lowercase English word");
    }
}

static void compare_words(const char *secret, const char *guess, int *bulls, int *cows)
{
    int a[26] = {0}, b[26] = {0};
    *bulls = 0;
    *cows = 0;
    for (int i = 0; i < WORD_LENGTH; ++i) {
        if (secret[i] == guess[i]) {
            ++*bulls;
        } else {
            ++a[secret[i] - 'a'];
            ++b[guess[i] - 'a'];
        }
    }
    for (int i = 0; i < 26; ++i)
        *cows += a[i] < b[i] ? a[i] : b[i];
}

static void guess_word(int index, const char *word)
{
    int game = clients[index].game;
    if (game == -1 || !games[game].started) {
        tell(index, "ERROR: game has not started", EVENT);
        return;
    }
    if (!word_valid(word)) {
        tell(index, "ERROR: use exactly five lowercase letters a-z", EVENT);
        return;
    }
    int bulls, cows;
    compare_words(games[game].secret, word, &bulls, &cows);
    Buffer b = {0};
    append(&b, "RESULT ");
    append(&b, word);
    append(&b, " bulls=");
    append_number(&b, (uint64_t)bulls);
    append(&b, " cows=");
    append_number(&b, (uint64_t)cows);
    tell(index, b.text, EVENT);
    if (bulls == WORD_LENGTH) {
        b = (Buffer){0};
        append(&b, "WINNER ");
        append(&b, clients[index].name);
        append(&b, " word=");
        append(&b, games[game].secret);
        broadcast(game, b.text);
        for (int i = 0; i < MAX_CLIENTS; ++i)
            if (clients[i].fd != -1 && clients[i].game == game)
                clients[i].game = -1;
        games[game] = (Game){0};
    }
}

static void command(int index, char *line)
{
    char *args[4];
    int n = tokenize(line, args, 4);
    if (n <= 0) {
        tell(index, "ERROR: invalid command", EVENT);
        return;
    }
    if (n == 1 && !strcmp(args[0], "quit")) {
        tell(index, "BYE", SERVER_STOP);
        clients[index].dead = 1;
    } else if (n == 1 && !strcmp(args[0], "leave")) {
        leave_game(index);
        tell(index, "LOBBY", EVENT);
    } else if (n == 1 && !strcmp(args[0], "list")) {
        tell(index, "GAMES", EVENT);
        for (int g = 0; g < MAX_GAMES; ++g) {
            if (!games[g].used)
                continue;
            Buffer b = {0};
            append(&b, games[g].name);
            append(&b, games[g].started ? " running " : " waiting ");
            append_number(&b, (uint64_t)members(g));
            append(&b, "/");
            append_number(&b, (uint64_t)games[g].capacity);
            tell(index, b.text, EVENT);
        }
        tell(index, "END GAMES", EVENT);
    } else if (n == 2 && !strcmp(args[0], "guess")) {
        guess_word(index, args[1]);
    } else if (n == 2 && !strcmp(args[0], "join")) {
        if (clients[index].game != -1) {
            tell(index, "ERROR: leave your current game first", EVENT);
            return;
        }
        for (int g = 0; g < MAX_GAMES; ++g)
            if (games[g].used && !strcmp(games[g].name, args[1])) {
                if (games[g].started || members(g) >= games[g].capacity)
                    tell(index, "ERROR: game already started or full", EVENT);
                else
                    join_game(index, g);
                return;
            }
        tell(index, "ERROR: game not found", EVENT);
    } else if (n == 3 && !strcmp(args[0], "create")) {
        char *end;
        errno = 0;
        long capacity = strtol(args[2], &end, 10);
        if (!token_valid(args[1]) || args[2] == end || *end || errno
            || capacity < 2 || capacity > MAX_PLAYERS || clients[index].game != -1) {
            tell(index, "ERROR: create NAME PLAYERS (2..16), from lobby", EVENT);
            return;
        }
        int free_game = -1;
        for (int g = 0; g < MAX_GAMES; ++g) {
            if (games[g].used && !strcmp(games[g].name, args[1])) {
                tell(index, "ERROR: game name already exists", EVENT);
                return;
            }
            if (!games[g].used)
                free_game = g;
        }
        if (free_game == -1) {
            tell(index, "ERROR: game limit reached", EVENT);
            return;
        }
        uint32_t random;
        if (random_bytes(&random, sizeof(random)) == -1) {
            report("random word");
            tell(index, "ERROR: cannot choose word", EVENT);
            return;
        }
        Game *g = &games[free_game];
        *g = (Game){.used = 1, .capacity = (int)capacity};
        memcpy(g->name, args[1], strlen(args[1]) + 1);
        memcpy(g->secret, words[random % word_count], WORD_LENGTH + 1);
        join_game(index, free_game);
    } else {
        tell(index, "ERROR: use create NAME N | join NAME | guess WORD | list | leave | quit",
             EVENT);
    }
}

static void connect_client(const Packet *p, const char *directory)
{
    char name[TEXT_SIZE], path[PATH_SIZE];
    client_name(name, p->pid, p->nonce);
    if (path_join(path, directory, name) == -1)
        return;
    int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd == -1)
        return;
    if (!safe_fifo(fd)) {
        close(fd);
        return;
    }
    int slot = -1;
    const char *error = NULL;
    if (!token_valid(p->text))
        error = "ERROR: invalid login";
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (clients[i].fd == -1) {
            slot = i;
        } else {
            if (clients[i].pid == p->pid && clients[i].nonce == p->nonce) {
                close(fd);
                return;
            }
            if (!strcmp(clients[i].name, p->text))
                error = "ERROR: login already connected";
        }
    }
    if (slot == -1)
        error = "ERROR: client limit reached";
    if (error) {
        Packet reply = {.magic = MAGIC, .type = SERVER_STOP,
                        .pid = p->pid, .nonce = p->nonce, .server = getpid()};
        memcpy(reply.text, error, strlen(error) + 1);
        send_packet(fd, &reply);
        close(fd);
        return;
    }
    clients[slot] = (Client){.fd = fd, .game = -1, .pid = p->pid, .nonce = p->nonce};
    memcpy(clients[slot].name, p->text, strlen(p->text) + 1);
    memcpy(clients[slot].path, path, strlen(path) + 1);
    tell(slot, "WELCOME. create NAME N | join NAME | guess WORD | list | leave | quit",
         WELCOME);
}

static void handle_packet(Packet *p, const char *directory)
{
    if (p->magic != MAGIC || p->pid <= 1 || p->pid > INT_MAX ||
        !p->nonce || !memchr(p->text, '\0', TEXT_SIZE))
        return;
    if (p->type == CONNECT) {
        connect_client(p, directory);
        return;
    }
    if (p->type != COMMAND)
        return;
    for (int i = 0; i < MAX_CLIENTS; ++i)
        if (clients[i].fd != -1 && !clients[i].dead &&
            clients[i].pid == p->pid && clients[i].nonce == p->nonce) {
            command(i, p->text);
            return;
        }
}

int main(int argc, char **argv)
{
    if (argc > 3) {
        output(2, "Usage: ./server [IPC_DIRECTORY [WORD_FILE]]\n");
        return 1;
    }
    const char *directory = argc >= 2 ? argv[1] : "./game-ipc";
    const char *word_file = argc == 3 ? argv[2] : "./words.txt";
    char path[PATH_SIZE];
    if (strlen(directory) > 180 || path_join(path, directory, "requests") == -1) {
        output(2, "IPC directory path is too long\n");
        return 1;
    }
    if (load_words(word_file) == -1) {
        report("load words (1..4096 words, five lowercase letters per line)");
        return 1;
    }
    if (mkdir(directory, 0700) == -1) {
        report("mkdir IPC directory (choose a new path if it exists)");
        return 1;
    }
    if (mkfifo(path, 0600) == -1) {
        report("mkfifo requests");
        rmdir(directory);
        return 1;
    }
    int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd == -1) {
        report("open requests");
        unlink(path);
        rmdir(directory);
        return 1;
    }
    struct sigaction action = {.sa_handler = stop_server};
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) == -1 ||
        sigaction(SIGTERM, &action, NULL) == -1 ||
        signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        report("signal setup");
        close(fd);
        unlink(path);
        rmdir(directory);
        return 1;
    }
    for (int i = 0; i < MAX_CLIENTS; ++i)
        clients[i] = (Client){.fd = -1, .game = -1};
    output(1, "SERVER READY\n");
    Packet packet;
    size_t used = 0;
    int status = 0;
    while (!stopping) {
        struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
        int ready = poll(&poll_fd, 1, 200);
        if (ready == -1 && errno != EINTR) {
            report("poll");
            status = 1;
            break;
        }
        if (ready > 0 && (poll_fd.revents & POLLIN)) {
            ssize_t n = read(fd, (char *)&packet + used, sizeof(packet) - used);
            if (n > 0) {
                used += (size_t)n;
                if (used == sizeof(packet)) {
                    handle_packet(&packet, directory);
                    used = 0;
                }
            } else if (n == -1 && errno != EAGAIN && errno != EINTR) {
                report("read requests");
                status = 1;
                break;
            }
        }
        for (int i = 0; i < MAX_CLIENTS; ++i)
            if (clients[i].fd != -1) {
                if (kill((pid_t)clients[i].pid, 0) == -1 && errno == ESRCH)
                    clients[i].dead = 1;
                if (clients[i].dead)
                    remove_client(i);
            }
    }
    for (int i = 0; i < MAX_CLIENTS; ++i)
        if (clients[i].fd != -1) {
            tell(i, "SERVER STOPPED", SERVER_STOP);
            remove_client(i);
        }
    if (close(fd) == -1) {
        report("close requests");
        status = 1;
    }
    if (unlink(path) == -1) {
        report("unlink requests");
        status = 1;
    }
    if (rmdir(directory) == -1) {
        report("rmdir IPC directory");
        status = 1;
    }
    return status;
}
