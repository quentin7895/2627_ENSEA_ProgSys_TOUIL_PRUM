#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WELCOME_MESSAGE "Bienvenue dans le Shell ENSEA.\nPour quitter, tapez 'exit'.\n"
#define PROMPT          "enseash % "

#define MAX_MESSAGE_LENGTH 256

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

int main(void)
{
    display_welcome();
    display_prompt();

    return EXIT_SUCCESS;
}