#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define WELCOME_MESSAGE    "Bienvenue dans le Shell ENSEA.\nPour quitter, tapez 'exit'.\n"
#define PROMPT             "enseash % "

#define PROMPT_EXIT_FORMAT   "enseash [exit:%d] %% "
#define PROMPT_SIGNAL_FORMAT "enseash [sign:%d] %% "
#define FORK_ERROR_MESSAGE "Error: fork failed\n"
#define EXEC_ERROR_MESSAGE "Error: command not found\n"
#define GOODBYE_MESSAGE    "Bye bye...\n"

#define EXIT_COMMAND "exit"

#define MAX_MESSAGE_LENGTH 256
#define MAX_COMMAND_LENGTH 128
#define MAX_PROMPT_LENGTH  64

#define NO_PREVIOUS_COMMAND -1

static void write_message(const char *message)
{
    size_t length = strnlen(message, MAX_MESSAGE_LENGTH);
    write(STDOUT_FILENO, message, length);
}

static void display_welcome(void)
{
    write_message(WELCOME_MESSAGE);
}

static void display_prompt(int last_status)
{
    char prompt[MAX_PROMPT_LENGTH];

    if (last_status == NO_PREVIOUS_COMMAND) {
        write_message(PROMPT);
        return;
    }

    if (WIFEXITED(last_status)) {
        snprintf(prompt, MAX_PROMPT_LENGTH, PROMPT_EXIT_FORMAT,
                 WEXITSTATUS(last_status));
    } else if (WIFSIGNALED(last_status)) {
        snprintf(prompt, MAX_PROMPT_LENGTH, PROMPT_SIGNAL_FORMAT,
                 WTERMSIG(last_status));
    } else {
        write_message(PROMPT);
        return;
    }
    write_message(prompt);
}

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


static int execute_command(const char *command)
{
    pid_t pid = fork();

    if (pid == -1) {
        write_message(FORK_ERROR_MESSAGE);
        return NO_PREVIOUS_COMMAND;
    }

    if (pid == 0) {
        execlp(command, command, (char *)NULL);
        write_message(EXEC_ERROR_MESSAGE);
        exit(EXIT_FAILURE);
    }

    int status;
    wait(&status);
    return status;
}

int main(void)
{
    char command[MAX_COMMAND_LENGTH];
    int last_status = NO_PREVIOUS_COMMAND;

    display_welcome();

    while (1) {
        display_prompt(last_status);

        ssize_t bytes_read = read_command(command);
        if (bytes_read <= 0) {

            write_message("\n");
            break;
        }

        if (strnlen(command, MAX_COMMAND_LENGTH) == 0) {
            continue;
        }

        if (strncmp(command, EXIT_COMMAND, MAX_COMMAND_LENGTH) == 0) {
            break;
        }

        last_status = execute_command(command);
    }

    write_message(GOODBYE_MESSAGE);
    return EXIT_SUCCESS;
}