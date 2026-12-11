#ifndef _S3_H_
#define _S3_H_

///See reference for what these libraries provide
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <glob.h>
#include <signal.h>

///Constants for array sizes, defined for clarity and code readability
#define MAX_LINE 1024
#define MAX_ARGS 128
#define MAX_PROMPT_LEN 256
#define MAX_HISTORY 100
#define MAX_PATH_LEN 4096              ///Directory paths, kept separate from the prompt size
#define MAX_CMDS (MAX_LINE / 2 + 1)    ///Most ';' or '|' parts a 1023-character line can hold

///Enum for readable argument indices (use where required)
enum ArgIndex
{
    ARG_PROGNAME,
    ARG_1,
    ARG_2,
    ARG_3,
};

///With inline functions, the compiler replaces the function call 
///with the actual function code;
///inline improves speed and readability; meant for short functions (a few lines).
///the static here avoids linker errors from multiple definitions (needed with inline).
static inline void reap()
{
    wait(NULL);
}

//shell I/O
void construct_shell_prompt(char shell_prompt[]);
void read_command_line(char line[]);
void init_lwd(char lwd[]);
void handle_sigint(int sig);
void setup_signals(void);

//command history
void add_history(const char line[]);
void print_history(void);
int expand_history(char line[]);

//split commands
void parse_words(char line[], char *args[], int *argsc, int *redirect_pos, int has_glob[]);
int expand_globs(char *args[], int *argsc, int *redirect_pos, int has_glob[], glob_t *gl);
char *find_top_level(char line[], char type);
int command_with_pipes(char line[]);
int split_function(char line[], char *commands[], char type);
int detect_subshell(char line[]);
char *remove_blank(char line[]);

//child process
void child(char *args[]);
void child_with_output_redirected(char *args[], char *filename, int append);
void child_with_input_redirected(char *args[], char *filename);
void connect_pipes(int in_fd, int out[]);
void wait_for_children(void);

//main program launching functions
void run_cd(char *args[], int argsc, char lwd[]);
void launch_program(char *args[], int argsc, int in_fd, int out[]);
void launch_program_with_redirection(char *args[], int argsc, int in_fd, int out[], int pos);
void launch_pipeline_with_lwd(char line[], char lwd[]);
void launch_subshell(char line[], char lwd[], int in_fd, int out[]);
void launch_command(char line[], char lwd[], int in_fd, int out[], int in_pipeline);
void dispatch_command(char *args[], int argsc, int redirect_pos, char lwd[], int in_fd, int out[], int in_pipeline);

//absolute path of  running s3 binary, to launch subshells
extern char shell_path[MAX_PATH_LEN];

//main execution function
void execute_batch(char line[], char lwd[]);
int validate_line(char line[]);
int validate_command(char cmd[]);
void init_shell_path(char *argv0);

#endif