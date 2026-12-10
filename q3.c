#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/* Messages displayed by the shell */
#define WELCOME_MESSAGE    "Bienvenue dans le Shell ENSEA.\nPour quitter, tapez 'exit'.\n"
#define PROMPT             "enseash % "
#define FORK_ERROR_MESSAGE "Error: fork failed\n"
#define EXEC_ERROR_MESSAGE "Error: command not found\n"
#define GOODBYE_MESSAGE    "Bye bye...\n"

/* Built-in command that leaves the shell */
#define EXIT_COMMAND "exit"

/* Upper bound used by strnlen to avoid reading past a missing '\0' */
#define MAX_MESSAGE_LENGTH 256
/* Maximum size of a command typed by the user, '\0' included */
#define MAX_COMMAND_LENGTH 128

/* Writes a null-terminated string to standard output without printf */
static void write_message(const char *message)
{
    size_t length = strnlen(message, MAX_MESSAGE_LENGTH);
    write(STDOUT_FILENO, message, length);
}

static void display_welcome(void)
{
    write_message(WELCOME_MESSAGE);
}

static void display_prompt(void)
{
    write_message(PROMPT);
}

/*
 * Reads one line from standard input into buffer and removes the trailing
 * newline. Returns the number of bytes read, 0 on end of input (Ctrl+D)
 * or a negative value on error.
 */
static ssize_t read_command(char *buffer)
{
    ssize_t bytes_read = read(STDIN_FILENO, buffer, MAX_COMMAND_LENGTH - 1);

    if (bytes_read <= 0) {
        return bytes_read;
    }

    buffer[bytes_read] = '\0';
    if (buffer[bytes_read - 1] == '\n') {
        buffer[bytes_read - 1] = '\0';
    }
    return bytes_read;
}

/*
 * Runs a command without arguments in a child process and waits for it.
 * execlp searches the command in the PATH, so "date" or "ls" work directly.
 */
static void execute_command(const char *command)
{
    pid_t pid = fork();

    if (pid == -1) {
        write_message(FORK_ERROR_MESSAGE);
        return;
    }

    if (pid == 0) {
        /* Child: replace this process with the requested program */
        execlp(command, command, (char *)NULL);
        /* Only reached if execlp failed */
        write_message(EXEC_ERROR_MESSAGE);
        exit(EXIT_FAILURE);
    }

    /* Parent: wait for the child before showing the prompt again */
    int status;
    wait(&status);
}

int main(void)
{
    char command[MAX_COMMAND_LENGTH];

    display_welcome();

    while (1) {
        display_prompt();

        ssize_t bytes_read = read_command(command);
        if (bytes_read <= 0) {
            /* Ctrl+D (end of input) or read error: the cursor is still
               after the prompt, so go to a new line before leaving */
            write_message("\n");
            break;
        }

        if (strnlen(command, MAX_COMMAND_LENGTH) == 0) {
            /* Empty line: just show the prompt again */
            continue;
        }

        if (strncmp(command, EXIT_COMMAND, MAX_COMMAND_LENGTH) == 0) {
            /* Built-in "exit": handled by the shell itself, no fork */
            break;
        }

        execute_command(command);
    }

    write_message(GOODBYE_MESSAGE);
    return EXIT_SUCCESS;
}
