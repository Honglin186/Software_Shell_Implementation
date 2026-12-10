#include "s3.h"

int main(int argc, char *argv[]){
    // input commands line
    char line[MAX_LINE];

    /// the last working directory
    char lwd[MAX_PROMPT_LEN-6];
    init_lwd(lwd);
    init_shell_path(argv[0]);

    //subshell mode: s3 -c "commands" runs the commands once, then exits
    if (argc == 3 && strcmp(argv[1], "-c") == 0) {
        strncpy(line, argv[2], MAX_LINE - 1);
        line[MAX_LINE - 1] = '\0';
        execute_batch(line, lwd);
        return 0;
    }

    //Ctrl+C stops the running command, not the shell
    setup_signals();

    while (1) {
        read_command_line(line);
        execute_batch(line, lwd);
    }
    return 0;
}