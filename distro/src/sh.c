#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_TOKENS 256
#define MAX_COMMANDS 32
#define MAX_ARGS 64

enum token_type { WORD, PIPE, INPUT, OUTPUT, APPEND };
struct token { enum token_type type; char *text; };
struct command {
    char *argv[MAX_ARGS + 1];
    int argc;
    const char *input;
    const char *output;
    int append;
};

static int last_status;
static int exit_requested;
static int exit_status;

static int add_char(char **text, size_t *length, size_t *capacity, char value)
{
    if (*length + 2 > *capacity) {
        size_t next = *capacity ? *capacity * 2 : 32;
        char *new_text = realloc(*text, next);
        if (!new_text) return -1;
        *text = new_text;
        *capacity = next;
    }
    (*text)[(*length)++] = value;
    (*text)[*length] = '\0';
    return 0;
}

static int add_text(char **text, size_t *length, size_t *capacity,
                    const char *value)
{
    for (; *value; value++)
        if (add_char(text, length, capacity, *value) < 0) return -1;
    return 0;
}

static int add_variable(const char **cursor, char **text, size_t *length,
                        size_t *capacity)
{
    const char *p = *cursor + 1;
    const char *start;
    size_t size;
    if (*p == '?') {
        char number[16];
        snprintf(number, sizeof(number), "%d", last_status);
        *cursor = p + 1;
        return add_text(text, length, capacity, number);
    }
    if (*p == '{') {
        start = ++p;
        while (*p && *p != '}') p++;
        if (*p != '}') return -2;
        size = (size_t)(p - start);
        *cursor = p + 1;
    } else if (isalpha((unsigned char)*p) || *p == '_') {
        start = p;
        while (isalnum((unsigned char)*p) || *p == '_') p++;
        size = (size_t)(p - start);
        *cursor = p;
    } else {
        *cursor = p;
        return add_char(text, length, capacity, '$');
    }
    char *name = strndup(start, size);
    if (!name) return -1;
    const char *value = getenv(name);
    free(name);
    return value ? add_text(text, length, capacity, value) : 0;
}

static void free_tokens(struct token *tokens, int count)
{
    for (int i = 0; i < count; i++) free(tokens[i].text);
}

static int tokenize(const char *line, struct token *tokens, int *count)
{
    const char *p = line;
    *count = 0;
    while (*p) {
        while (isspace((unsigned char)*p)) p++;
        if (!*p || *p == '#') break;
        if (*count >= MAX_TOKENS) {
            fprintf(stderr, "sh: too many words\n");
            return -1;
        }
        enum token_type type;
        if (*p == '|') type = PIPE;
        else if (*p == '<') type = INPUT;
        else if (*p == '>') type = p[1] == '>' ? APPEND : OUTPUT;
        else type = WORD;
        if (type != WORD) {
            tokens[(*count)++] = (struct token){type, NULL};
            p += type == APPEND ? 2 : 1;
            continue;
        }
        char *word = NULL;
        size_t length = 0, capacity = 0;
        int quote = 0, error = 0;
        int started = 0;
        while (*p) {
            char ch = *p;
            if (!quote && (isspace((unsigned char)ch) || ch == '|' ||
                           ch == '<' || ch == '>')) break;
            started = 1;
            if (ch == '\\' && quote != '\'') {
                p++;
                if (!*p) { error = -2; break; }
                if (add_char(&word, &length, &capacity, *p++) < 0) {
                    error = -1; break;
                }
                continue;
            }
            if (ch == '\'' && quote != '"') {
                quote = quote == '\'' ? 0 : '\'';
                p++;
                continue;
            }
            if (ch == '"' && quote != '\'') {
                quote = quote == '"' ? 0 : '"';
                p++;
                continue;
            }
            if (ch == '$' && quote != '\'') {
                error = add_variable(&p, &word, &length, &capacity);
                if (error) break;
                continue;
            }
            if (add_char(&word, &length, &capacity, ch) < 0) {
                error = -1; break;
            }
            p++;
        }
        if (quote || error) {
            fprintf(stderr, "sh: %s\n", error == -1 ? "out of memory" :
                    "unfinished quote or escape");
            free(word);
            return -1;
        }
        if (started && !word) {
            word = strdup("");
            if (!word) return -1;
        }
        tokens[(*count)++] = (struct token){WORD, word};
    }
    return 0;
}

static int builtin(struct command *cmd, int *handled, int in_child)
{
    const char *name = cmd->argv[0];
    *handled = 1;
    if (strcmp(name, "cd") == 0) {
        if (cmd->argc > 2) {
            fprintf(stderr, "cd: usage: cd [directory]\n");
            return 2;
        }
        const char *path = cmd->argc == 2 ? cmd->argv[1] : getenv("HOME");
        if (!path) path = "/";
        if (chdir(path) < 0) { perror(path); return 1; }
        return 0;
    }
    if (strcmp(name, "export") == 0) {
        if (cmd->argc == 1) {
            extern char **environ;
            for (char **item = environ; *item; item++) puts(*item);
            return 0;
        }
        for (int i = 1; i < cmd->argc; i++) {
            char *equal = strchr(cmd->argv[i], '=');
            if (!equal || equal == cmd->argv[i]) {
                fprintf(stderr, "export: expected NAME=value\n");
                return 2;
            }
            *equal = '\0';
            int status = setenv(cmd->argv[i], equal + 1, 1);
            *equal = '=';
            if (status < 0) { perror("export"); return 1; }
        }
        return 0;
    }
    if (strcmp(name, "unset") == 0) {
        for (int i = 1; i < cmd->argc; i++)
            if (unsetenv(cmd->argv[i]) < 0) { perror("unset"); return 1; }
        return 0;
    }
    if (strcmp(name, "exit") == 0) {
        if (cmd->argc > 2) {
            fprintf(stderr, "exit: too many arguments\n");
            return 2;
        }
        int status = last_status;
        if (cmd->argc > 1) {
            char *end;
            errno = 0;
            long value = strtol(cmd->argv[1], &end, 10);
            if (errno || *end) {
                fprintf(stderr, "exit: expected a number\n");
                return 2;
            }
            status = (int)(value & 255);
        }
        if (!in_child) {
            exit_requested = 1;
            exit_status = status & 255;
        }
        return status & 255;
    }
    if (strcmp(name, "help") == 0) {
        puts("Planux sh: cd export unset exit help; | < > >> ; and $NAME");
        puts("Commands: ls cp cat mkdir rm pwd echo printf touch uname sleep true false suspend hibernate doctor wifi poweroff reboot");
        return 0;
    }
    *handled = 0;
    return 0;
}

static int is_builtin(const char *name)
{
    return strcmp(name, "cd") == 0 || strcmp(name, "export") == 0 ||
           strcmp(name, "unset") == 0 || strcmp(name, "exit") == 0 ||
           strcmp(name, "help") == 0;
}

static int redirect_files(const struct command *cmd)
{
    if (cmd->input) {
        int fd = open(cmd->input, O_RDONLY);
        if (fd < 0) { perror(cmd->input); return -1; }
        if (dup2(fd, STDIN_FILENO) < 0) { perror("dup2"); close(fd); return -1; }
        close(fd);
    }
    if (cmd->output) {
        int flags = O_WRONLY | O_CREAT | (cmd->append ? O_APPEND : O_TRUNC);
        int fd = open(cmd->output, flags, 0666);
        if (fd < 0) { perror(cmd->output); return -1; }
        if (dup2(fd, STDOUT_FILENO) < 0) { perror("dup2"); close(fd); return -1; }
        close(fd);
    }
    return 0;
}

static int run_parent_builtin(struct command *cmd)
{
    int saved_in = dup(STDIN_FILENO), saved_out = dup(STDOUT_FILENO);
    if (saved_in < 0 || saved_out < 0) {
        perror("sh: dup");
        if (saved_in >= 0) close(saved_in);
        if (saved_out >= 0) close(saved_out);
        return 1;
    }
    int result = 1, handled;
    if (redirect_files(cmd) == 0)
        result = builtin(cmd, &handled, 0);
    fflush(stdout);
    dup2(saved_in, STDIN_FILENO);
    dup2(saved_out, STDOUT_FILENO);
    close(saved_in);
    close(saved_out);
    return result;
}

static int run_pipeline(struct command *cmds, int count)
{
    int handled;
    if (count == 1 && is_builtin(cmds[0].argv[0]))
        return run_parent_builtin(&cmds[0]);
    pid_t children[MAX_COMMANDS];
    int previous = -1, spawned = 0, failure = 0;
    for (int i = 0; i < count; i++) {
        int next[2] = {-1, -1};
        if (i + 1 < count && pipe(next) < 0) {
            perror("sh: pipe"); failure = 1; break;
        }
        pid_t pid = fork();
        if (pid < 0) {
            perror("sh: fork");
            if (next[0] >= 0) { close(next[0]); close(next[1]); }
            failure = 1; break;
        }
        if (pid == 0) {
            signal(SIGINT, SIG_DFL);
            if (previous >= 0 && dup2(previous, STDIN_FILENO) < 0) _exit(1);
            if (next[1] >= 0 && dup2(next[1], STDOUT_FILENO) < 0) _exit(1);
            if (previous >= 0) close(previous);
            if (next[0] >= 0) close(next[0]);
            if (next[1] >= 0) close(next[1]);
            if (redirect_files(&cmds[i]) < 0) _exit(1);
            int result = builtin(&cmds[i], &handled, 1);
            if (handled) { fflush(stdout); _exit(result); }
            execvp(cmds[i].argv[0], cmds[i].argv);
            perror(cmds[i].argv[0]);
            _exit(errno == ENOENT ? 127 : 126);
        }
        children[spawned++] = pid;
        if (previous >= 0) close(previous);
        if (next[1] >= 0) close(next[1]);
        previous = next[0];
    }
    if (previous >= 0) close(previous);
    int result = failure ? 1 : 0;
    for (int i = 0; i < spawned; i++) {
        int status;
        while (waitpid(children[i], &status, 0) < 0) {
            if (errno == EINTR) continue;
            perror("sh: waitpid");
            status = -1;
            break;
        }
        if (i == spawned - 1 && !failure)
            result = status < 0 ? 1 : WIFEXITED(status) ? WEXITSTATUS(status) :
                     WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 1;
    }
    return result;
}

static int execute_text(const char *text)
{
    struct token tokens[MAX_TOKENS];
    int token_count = 0;
    if (tokenize(text, tokens, &token_count) < 0) {
        free_tokens(tokens, token_count);
        return 2;
    }
    if (token_count == 0) return last_status;
    struct command cmds[MAX_COMMANDS];
    memset(cmds, 0, sizeof(cmds));
    int count = 1, error = 0;
    for (int i = 0; i < token_count; i++) {
        struct command *cmd = &cmds[count - 1];
        if (tokens[i].type == WORD) {
            if (cmd->argc == MAX_ARGS) { error = 1; break; }
            cmd->argv[cmd->argc++] = tokens[i].text;
            cmd->argv[cmd->argc] = NULL;
        } else if (tokens[i].type == PIPE) {
            if (!cmd->argc || count == MAX_COMMANDS) { error = 1; break; }
            count++;
        } else {
            if (i + 1 == token_count || tokens[i + 1].type != WORD) {
                error = 1; break;
            }
            if (tokens[i].type == INPUT) cmd->input = tokens[++i].text;
            else {
                cmd->output = tokens[++i].text;
                cmd->append = tokens[i - 1].type == APPEND;
            }
        }
    }
    if (!cmds[count - 1].argc) error = 1;
    int result;
    if (error) {
        fprintf(stderr, "sh: malformed command, pipe, or redirection\n");
        result = 2;
    } else {
        result = run_pipeline(cmds, count);
    }
    free_tokens(tokens, token_count);
    return result;
}

static int run_line(const char *line)
{
    const char *start = line;
    int quote = 0, escaped = 0;
    for (const char *p = line; ; p++) {
        char ch = *p;
        if (!ch || (!quote && !escaped && (ch == ';' || ch == '\n'))) {
            char *part = strndup(start, (size_t)(p - start));
            if (!part) { perror("sh: malloc"); return 1; }
            last_status = execute_text(part);
            free(part);
            if (exit_requested || !ch) break;
            start = p + 1;
            escaped = 0;
            continue;
        }
        if (!quote && !escaped && ch == '#' &&
            (p == start || isspace((unsigned char)p[-1]))) {
            char *part = strndup(start, (size_t)(p - start));
            if (!part) { perror("sh: malloc"); return 1; }
            last_status = execute_text(part);
            free(part);
            break;
        }
        if (escaped) { escaped = 0; continue; }
        if (ch == '\\' && quote != '\'') { escaped = 1; continue; }
        if (ch == '\'' && quote != '"') quote = quote == '\'' ? 0 : '\'';
        else if (ch == '"' && quote != '\'') quote = quote == '"' ? 0 : '"';
    }
    return last_status;
}

static int run_stream(FILE *input, int interactive)
{
    char *line = NULL;
    size_t capacity = 0;
    while (!exit_requested) {
        if (interactive) {
            char *cwd = getcwd(NULL, 0);
            fprintf(stderr, "[planux %s]# ", cwd ? cwd : "?");
            free(cwd);
        }
        errno = 0;
        ssize_t size = getline(&line, &capacity, input);
        if (size < 0) {
            if (ferror(input) && errno == EINTR) {
                clearerr(input);
                continue;
            }
            break;
        }
        run_line(line);
    }
    free(line);
    return exit_requested ? exit_status : last_status;
}

int main(int argc, char **argv)
{
    signal(SIGINT, SIG_IGN);
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 3 && (strcmp(argv[1], "-c") == 0 || strcmp(argv[1], "-lc") == 0))
        return run_line(argv[2]);
    if (argc == 2) {
        FILE *file = fopen(argv[1], "r");
        if (!file) { perror(argv[1]); return 1; }
        int result = run_stream(file, 0);
        fclose(file);
        return result;
    }
    if (argc != 1) {
        fprintf(stderr, "sh: usage: sh [-c command | script]\n");
        return 2;
    }
    return run_stream(stdin, isatty(STDIN_FILENO));
}
