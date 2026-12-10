#include <fcntl.h>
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
#define OPEN_ERROR_MESSAGE "Error: cannot open redirection file\n"
#define PIPE_ERROR_MESSAGE "Error: pipe failed\n"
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

/* Redirection operators (must be separated by spaces: "ls > file.txt") */
#define INPUT_REDIRECTION  "<"
#define OUTPUT_REDIRECTION ">"
/* Pipe operator: "ls | wc -l" (one pipe at most) */
#define PIPE_OPERATOR '|'
/* Indexes of the two ends of a pipe created by pipe() */
#define PIPE_READ_END  0
#define PIPE_WRITE_END 1
/* Value meaning "keep the terminal" instead of a pipe end */
#define NO_PIPE -1
/* Length of an operator, used by strncmp */
#define OPERATOR_LENGTH 2
/* Permissions of a file created by '>': rw-r--r-- */
#define OUTPUT_FILE_PERMISSIONS 0644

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

/* Words of a command once parsed, plus its optional redirection files */
struct parsed_command {
    char *argv[MAX_ARGUMENTS + 1];
    char *input_file;   /* file after '<', or NULL */
    char *output_file;  /* file after '>', or NULL */
};

/*
 * Splits the command line into words, e.g. "wc -l < list.txt" gives
 * argv = {"wc", "-l", NULL} and input_file = "list.txt".
 * strtok modifies command in place by putting '\0' after each word, and the
 * pointers point into it. argv ends with NULL as execvp requires.
 * Returns the number of words in argv.
 */
static int parse_command(char *command, struct parsed_command *parsed)
{
    int argc = 0;
    char *word = strtok(command, ARGUMENT_SEPARATORS);

    parsed->input_file = NULL;
    parsed->output_file = NULL;

    while (word != NULL && argc < MAX_ARGUMENTS) {
        if (strncmp(word, INPUT_REDIRECTION, OPERATOR_LENGTH) == 0) {
            /* The next word is the file to read from */
            parsed->input_file = strtok(NULL, ARGUMENT_SEPARATORS);
        } else if (strncmp(word, OUTPUT_REDIRECTION, OPERATOR_LENGTH) == 0) {
            /* The next word is the file to write to */
            parsed->output_file = strtok(NULL, ARGUMENT_SEPARATORS);
        } else {
            parsed->argv[argc] = word;
            argc++;
        }
        word = strtok(NULL, ARGUMENT_SEPARATORS);
    }
    parsed->argv[argc] = NULL;
    return argc;
}

/*
 * Opens file_name and plugs it onto target_fd (STDIN_FILENO or STDOUT_FILENO)
 * with dup2, so the program reads/writes the file instead of the terminal.
 * Called in the child only. Exits the child if the file cannot be opened.
 */
static void redirect(const char *file_name, int flags, int target_fd)
{
    int file_fd = open(file_name, flags, OUTPUT_FILE_PERMISSIONS);

    if (file_fd == -1) {
        write_message(OPEN_ERROR_MESSAGE);
        exit(EXIT_FAILURE);
    }
    dup2(file_fd, target_fd);
    /* target_fd now refers to the file, the original descriptor is useless */
    close(file_fd);
}

/*
 * Forks a child that runs one parsed command. If input_fd/output_fd are not
 * NO_PIPE, they are plugged onto the child's stdin/stdout (pipe ends).
 * unused_fd is the other pipe end, closed in the child so the reader sees
 * the end of the data. Returns the pid of the child, or -1 on error.
 */
static pid_t launch_child(struct parsed_command *parsed,
                          int input_fd, int output_fd, int unused_fd)
{
    pid_t pid = fork();

    if (pid == -1) {
        write_message(FORK_ERROR_MESSAGE);
        return -1;
    }

    if (pid == 0) {
        /* Child: plug the pipe ends, then the file redirections */
        if (unused_fd != NO_PIPE) {
            close(unused_fd);
        }
        if (input_fd != NO_PIPE) {
            dup2(input_fd, STDIN_FILENO);
            close(input_fd);
        }
        if (output_fd != NO_PIPE) {
            dup2(output_fd, STDOUT_FILENO);
            close(output_fd);
        }
        if (parsed->input_file != NULL) {
            redirect(parsed->input_file, O_RDONLY, STDIN_FILENO);
        }
        if (parsed->output_file != NULL) {
            redirect(parsed->output_file, O_WRONLY | O_CREAT | O_TRUNC,
                     STDOUT_FILENO);
        }
        execvp(parsed->argv[0], parsed->argv);
        /* Only reached if execvp failed */
        write_message(EXEC_ERROR_MESSAGE);
        exit(EXIT_FAILURE);
    }

    return pid;
}

/* Runs a single command (no pipe) and returns its wait status */
static int execute_simple_command(char *command)
{
    struct parsed_command parsed;

    if (parse_command(command, &parsed) == 0) {
        /* Only spaces were typed: nothing to run */
        return NO_PREVIOUS_COMMAND;
    }

    pid_t pid = launch_child(&parsed, NO_PIPE, NO_PIPE, NO_PIPE);
    if (pid == -1) {
        return NO_PREVIOUS_COMMAND;
    }

    int status;
    waitpid(pid, &status, 0);
    return status;
}

/*
 * Runs "left | right": the stdout of left goes into the stdin of right
 * through a pipe. Returns the wait status of right, like bash does.
 */
static int execute_piped_command(char *left, char *right)
{
    struct parsed_command left_parsed;
    struct parsed_command right_parsed;
    int pipe_fds[2];

    /* Parse both sides before running anything (strtok is not reentrant,
       so the two calls must not overlap) */
    if (parse_command(left, &left_parsed) == 0
        || parse_command(right, &right_parsed) == 0) {
        write_message(EXEC_ERROR_MESSAGE);
        return NO_PREVIOUS_COMMAND;
    }

    if (pipe(pipe_fds) == -1) {
        write_message(PIPE_ERROR_MESSAGE);
        return NO_PREVIOUS_COMMAND;
    }

    /* Writer: its stdout goes into the pipe */
    pid_t left_pid = launch_child(&left_parsed, NO_PIPE,
                                  pipe_fds[PIPE_WRITE_END],
                                  pipe_fds[PIPE_READ_END]);
    /* Reader: its stdin comes from the pipe */
    pid_t right_pid = launch_child(&right_parsed, pipe_fds[PIPE_READ_END],
                                   NO_PIPE, pipe_fds[PIPE_WRITE_END]);

    /* The shell must close both ends, otherwise the reader never gets
       end of file and waits forever */
    close(pipe_fds[PIPE_READ_END]);
    close(pipe_fds[PIPE_WRITE_END]);

    int left_status;
    int right_status = NO_PREVIOUS_COMMAND;
    if (left_pid != -1) {
        waitpid(left_pid, &left_status, 0);
    }
    if (right_pid != -1) {
        waitpid(right_pid, &right_status, 0);
    }
    return right_status;
}

/*
 * Runs the command line, with or without a pipe, and returns the status
 * to display in the prompt.
 */
static int execute_command(char *command)
{
    char *pipe_position = strchr(command, PIPE_OPERATOR);

    if (pipe_position == NULL) {
        return execute_simple_command(command);
    }

    /* Cut the line in two: "ls | wc -l" -> "ls " and " wc -l" */
    *pipe_position = '\0';
    return execute_piped_command(command, pipe_position + 1);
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