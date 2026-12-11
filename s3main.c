#include "s3.h"

int main(int argc, char *argv[]){
    // input commands line
    char line[MAX_LINE];

    /// the last working directory
    char lwd[MAX_PATH_LEN];
    init_lwd(lwd);
    init_shell_path(argv[0]);

    //subshells are started as: s3 -c "commands" "previous directory"
    if ((argc == 3 || argc == 4) && strcmp(argv[1], "-c") == 0) {
        if (argc == 4) {
            strncpy(lwd, argv[3], MAX_PATH_LEN - 1);   //inherit the parent's cd - target
            lwd[MAX_PATH_LEN - 1] = '\0';
        }
        if (strlen(argv[2]) >= MAX_LINE) {
            fprintf(stderr, "s3: command too long\n");
            return 1;
        }
        strncpy(line, argv[2], MAX_LINE - 1);
        line[MAX_LINE - 1] = '\0';
        execute_batch(line, lwd);
        return 0;
    }

    //Ctrl+C stops the running command, not the shell
    setup_signals();

    //read stdin one byte at a time, so the shell never takes input
    //meant for a command it runs (e.g. when commands are piped into s3)
    setvbuf(stdin, NULL, _IONBF, 0);

    while (1) {
        read_command_line(line);
        if (expand_history(line) != 0) {
            continue;           //e.g. !99 when there is no command 99
        }
        add_history(line);      //saved before execute_batch splits the line up
        execute_batch(line, lwd);
    }
}