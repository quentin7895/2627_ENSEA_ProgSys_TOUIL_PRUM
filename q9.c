#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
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
/* Prompt while background jobs are running (%d = number of jobs) */
#define PROMPT_JOBS_FORMAT   "enseash [%d&] %% "
/* Messages about background jobs */
#define JOB_STARTED_FORMAT   "[%d] %d\n"
#define JOB_ENDED_FORMAT     "[%d]+  Ended: %s &\n"
#define FORK_ERROR_MESSAGE "Error: fork failed\n"
#define EXEC_ERROR_MESSAGE "Error: command not found\n"
#define OPEN_ERROR_MESSAGE "Error: cannot open redirection file\n"
#define PIPE_ERROR_MESSAGE "Error: pipe failed\n"
#define JOBS_FULL_MESSAGE  "Error: too many background jobs\n"
#define BACKGROUND_PIPE_MESSAGE "Error: '&' is not supported with a pipe\n"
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

/* Background operator, at the end of the line: "sleep 10 &" */
#define BACKGROUND_OPERATOR '&'
/* Maximum number of commands running in background at the same time */
#define MAX_BACKGROUND_JOBS 16
/* Size of the buffer used to format job messages */
#define MAX_JOB_MESSAGE_LENGTH (MAX_COMMAND_LENGTH + 32)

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
 * While background jobs are running, it shows their number instead.
 * snprintf only formats into a buffer: the output is still done by write.
 */
static void display_prompt(int last_status, long elapsed_ms, int running_jobs)
{
    char prompt[MAX_PROMPT_LENGTH];

    if (running_jobs > 0) {
        /* Jobs still running in background: show how many */
        snprintf(prompt, MAX_PROMPT_LENGTH, PROMPT_JOBS_FORMAT, running_jobs);
        write_message(prompt);
        return;
    }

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

/* States of a slot in the background job table */
#define JOB_FREE    0   /* slot unused */
#define JOB_RUNNING 1   /* command still running */
#define JOB_DONE    2   /* command ended, not yet reported to the user */

/* One command running in background */
struct background_job {
    volatile sig_atomic_t state;             /* JOB_FREE/RUNNING/DONE */
    pid_t pid;                               /* pid of the child */
    char command[MAX_COMMAND_LENGTH];        /* text shown when it ends */
    struct timespec start_time;              /* when it was launched */
    struct timespec end_time;                /* when it ended */
    int status;                              /* status given by wait4 */
};

/* Table of background jobs; job number = index + 1 */
static struct background_job background_jobs[MAX_BACKGROUND_JOBS];

/* Returns the number of jobs still running in background */
static int count_running_jobs(void)
{
    int count = 0;

    for (int i = 0; i < MAX_BACKGROUND_JOBS; i++) {
        if (background_jobs[i].state == JOB_RUNNING) {
            count++;
        }
    }
    return count;
}

/* Returns the index of a free slot in the table, or -1 if it is full */
static int find_free_job_slot(void)
{
    for (int i = 0; i < MAX_BACKGROUND_JOBS; i++) {
        if (background_jobs[i].state == JOB_FREE) {
            return i;
        }
    }
    return -1;
}

/*
 * SIGCHLD handler: the kernel calls it as soon as a child ends.
 * For each background job, wait4 with WNOHANG collects it if it has ended
 * (it returns 0 immediately if the job is still running). The end time is
 * taken right now, so the duration is exact even if the user only presses
 * Enter much later. Foreground commands are not touched: their pid is never
 * in the table, they are collected by their own wait4.
 */
static void handle_child_exit(int signal_number)
{
    (void)signal_number;
    int saved_errno = errno;   /* wait4 may change errno */
    struct rusage usage;
    int status;

    for (int i = 0; i < MAX_BACKGROUND_JOBS; i++) {
        struct background_job *job = &background_jobs[i];

        if (job->state == JOB_RUNNING
            && wait4(job->pid, &status, WNOHANG, &usage) > 0) {
            clock_gettime(CLOCK_MONOTONIC, &job->end_time);
            job->status = status;
            job->state = JOB_DONE;
        }
    }
    errno = saved_errno;
}

/*
 * Installs the SIGCHLD handler. SA_RESTART makes read and wait4 continue
 * normally when interrupted by the signal. SA_NOCLDSTOP: ignore children
 * that are only paused (Ctrl+Z), not ended.
 */
static void install_child_handler(void)
{
    struct sigaction action;

    memset(&action, 0, sizeof(action));
    action.sa_handler = handle_child_exit;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &action, NULL);
}

/*
 * Reports the background jobs that ended since the last prompt, like
 * "[1]+  Ended: sleep 10 &", and puts the status and duration of the last
 * one in the next prompt.
 */
static void report_finished_jobs(int *last_status, long *elapsed_ms)
{
    char message[MAX_JOB_MESSAGE_LENGTH];

    for (int i = 0; i < MAX_BACKGROUND_JOBS; i++) {
        struct background_job *job = &background_jobs[i];

        if (job->state != JOB_DONE) {
            continue;
        }
        *elapsed_ms = elapsed_milliseconds(&job->start_time, &job->end_time);
        *last_status = job->status;

        snprintf(message, MAX_JOB_MESSAGE_LENGTH, JOB_ENDED_FORMAT,
                 i + 1, job->command);
        write_message(message);
        job->state = JOB_FREE;
    }
}

/*
 * If the line ends with '&' (spaces allowed after it), removes it and
 * returns 1: the command must run in background. Returns 0 otherwise.
 */
static int remove_background_operator(char *command)
{
    int index = (int)strnlen(command, MAX_COMMAND_LENGTH) - 1;

    /* Skip the spaces at the end of the line */
    while (index >= 0 && (command[index] == ' ' || command[index] == '\t')) {
        index--;
    }
    if (index < 0 || command[index] != BACKGROUND_OPERATOR) {
        return 0;
    }

    /* Remove the '&' and the spaces before it: "sleep 10 &" -> "sleep 10" */
    command[index] = '\0';
    index--;
    while (index >= 0 && (command[index] == ' ' || command[index] == '\t')) {
        command[index] = '\0';
        index--;
    }
    return 1;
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

    /* wait4 on this pid only: a background job that ends meanwhile is not
       mistaken for this command (a plain wait() would take any child) */
    int status;
    struct rusage usage;
    wait4(pid, &status, 0, &usage);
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
    struct rusage usage;
    if (left_pid != -1) {
        wait4(left_pid, &left_status, 0, &usage);
    }
    if (right_pid != -1) {
        wait4(right_pid, &right_status, 0, &usage);
    }
    return right_status;
}

/*
 * Starts a command in background: the child is launched but the shell does
 * not wait for it. The job is stored in the table so that
 * the SIGCHLD handler can collect it when it ends.
 */
static void execute_background_command(char *command)
{
    char message[MAX_JOB_MESSAGE_LENGTH];
    struct parsed_command parsed;
    int slot = find_free_job_slot();

    if (slot == -1) {
        write_message(JOBS_FULL_MESSAGE);
        return;
    }
    if (strchr(command, PIPE_OPERATOR) != NULL) {
        write_message(BACKGROUND_PIPE_MESSAGE);
        return;
    }

    struct background_job *job = &background_jobs[slot];
    /* Keep the text before strtok cuts it into words */
    strncpy(job->command, command, MAX_COMMAND_LENGTH - 1);
    job->command[MAX_COMMAND_LENGTH - 1] = '\0';

    if (parse_command(command, &parsed) == 0) {
        return;
    }

    /* Block SIGCHLD while the job is being registered: a very short command
       could end before job->pid is set, and the handler would miss it */
    sigset_t child_signal;
    sigemptyset(&child_signal);
    sigaddset(&child_signal, SIGCHLD);
    sigprocmask(SIG_BLOCK, &child_signal, NULL);

    clock_gettime(CLOCK_MONOTONIC, &job->start_time);
    pid_t pid = launch_child(&parsed, NO_PIPE, NO_PIPE, NO_PIPE);
    if (pid != -1) {
        job->pid = pid;
        job->state = JOB_RUNNING;
    }

    /* A SIGCHLD received meanwhile is delivered now */
    sigprocmask(SIG_UNBLOCK, &child_signal, NULL);
    if (pid == -1) {
        return;
    }

    snprintf(message, MAX_JOB_MESSAGE_LENGTH, JOB_STARTED_FORMAT,
             slot + 1, (int)pid);
    write_message(message);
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

    install_child_handler();
    display_welcome();

    while (1) {
        /* Show the background jobs that ended since the last prompt */
        report_finished_jobs(&last_status, &elapsed_ms);
        display_prompt(last_status, elapsed_ms, count_running_jobs());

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

        if (remove_background_operator(command)) {
            /* "&": run it without waiting, the prompt comes back at once */
            execute_background_command(command);
            continue;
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