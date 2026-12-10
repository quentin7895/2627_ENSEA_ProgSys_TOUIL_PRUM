#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <sys/wait.h>
#include <unistd.h>

/* Messages displayed by the shell */
#define WELCOME_MESSAGE    "Bienvenue dans le Shell ENSEA.\nPour quitter, tapez 'exit'.\n"
#define PROMPT             "enseash % "

/* Prompts showing how the previous command ended and how long it took
   (first %d = exit code or signal number, %ld = duration in ms) */
#define PROMPT_EXIT_FORMAT   "enseash [exit:%d|%ldms] %% "
#define PROMPT_SIGNAL_FORMAT "enseash [sign:%d|%ldms] %% "
#define FORK_ERROR_MESSAGE "Error: fork failed\n"
#define EXEC_ERROR_MESSAGE "Error: command not found\n"
#define GOODBYE_MESSAGE    "Bye bye...\n"

/* Built-in command that leaves the shell */
#define EXIT_COMMAND "exit"

/* Upper bound used by strnlen to avoid reading past a missing '\0' */
#define MAX_MESSAGE_LENGTH 256
/* Maximum size of a command typed by the user, '\0' included */
#define MAX_COMMAND_LENGTH 128
/* Size of the buffer holding the formatted prompt */
#define MAX_PROMPT_LENGTH  64

/* Value of last_status before any command has been run */
#define NO_PREVIOUS_COMMAND -1

/* Maximum number of words in a command (program name + arguments) */
#define MAX_ARGUMENTS 32
/* Characters separating the words of a command */
#define ARGUMENT_SEPARATORS " \t"

/* Unit conversions for the execution time */
#define MILLISECONDS_PER_SECOND     1000
#define NANOSECONDS_PER_MILLISECOND 1000000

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

/*
 * Displays the prompt. After a command, it shows either its exit code
 * (normal termination) or the signal that killed it, and its duration.
 * snprintf only formats into a buffer: the output is still done by write.
 */
static void display_prompt(int last_status, long elapsed_ms)
{
    char prompt[MAX_PROMPT_LENGTH];

    if (last_status == NO_PREVIOUS_COMMAND) {
        write_message(PROMPT);
        return;
    }

    if (WIFEXITED(last_status)) {
        snprintf(prompt, MAX_PROMPT_LENGTH, PROMPT_EXIT_FORMAT,
                 WEXITSTATUS(last_status), elapsed_ms);
    } else if (WIFSIGNALED(last_status)) {
        snprintf(prompt, MAX_PROMPT_LENGTH, PROMPT_SIGNAL_FORMAT,
                 WTERMSIG(last_status), elapsed_ms);
    } else {
        write_message(PROMPT);
        return;
    }
    write_message(prompt);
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

/* Returns the time elapsed between start and end, in milliseconds */
static long elapsed_milliseconds(const struct timespec *start,
                                 const struct timespec *end)
{
    long seconds = end->tv_sec - start->tv_sec;
    long nanoseconds = end->tv_nsec - start->tv_nsec;

    return seconds * MILLISECONDS_PER_SECOND
           + nanoseconds / NANOSECONDS_PER_MILLISECOND;
}

/*
 * Splits the command line into words, e.g. "hostname -i" becomes
 * {"hostname", "-i", NULL}. strtok modifies command in place by putting
 * '\0' after each word, and argv points into it. The array ends with NULL
 * as execvp requires. Returns the number of words found.
 */
static int parse_arguments(char *command, char *argv[])
{
    int argc = 0;
    char *word = strtok(command, ARGUMENT_SEPARATORS);

    while (word != NULL && argc < MAX_ARGUMENTS) {
        argv[argc] = word;
        argc++;
        word = strtok(NULL, ARGUMENT_SEPARATORS);
    }
    argv[argc] = NULL;
    return argc;
}

/*
 * Runs a command with its arguments in a child process and waits for it.
 * execvp takes the arguments as an array and searches the program in PATH.
 * Returns the status filled by wait, to be decoded with the W* macros.
 */
static int execute_command(char *command)
{
    char *argv[MAX_ARGUMENTS + 1];

    if (parse_arguments(command, argv) == 0) {
        /* Only spaces were typed: nothing to run */
        return NO_PREVIOUS_COMMAND;
    }

    pid_t pid = fork();

    if (pid == -1) {
        write_message(FORK_ERROR_MESSAGE);
        return NO_PREVIOUS_COMMAND;
    }

    if (pid == 0) {
        /* Child: replace this process with the requested program */
        execvp(argv[0], argv);
        /* Only reached if execvp failed */
        write_message(EXEC_ERROR_MESSAGE);
        exit(EXIT_FAILURE);
    }

    /* Parent: wait for the child before showing the prompt again */
    int status;
    wait(&status);
    return status;
}

int main(void)
{
    char command[MAX_COMMAND_LENGTH];
    int last_status = NO_PREVIOUS_COMMAND;
    long elapsed_ms = 0;
    struct timespec start_time;
    struct timespec end_time;

    display_welcome();

    while (1) {
        display_prompt(last_status, elapsed_ms);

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

        /* CLOCK_MONOTONIC never jumps backwards, unlike the wall clock */
        clock_gettime(CLOCK_MONOTONIC, &start_time);
        last_status = execute_command(command);
        clock_gettime(CLOCK_MONOTONIC, &end_time);
        elapsed_ms = elapsed_milliseconds(&start_time, &end_time);
    }

    write_message(GOODBYE_MESSAGE);
    return EXIT_SUCCESS;
}