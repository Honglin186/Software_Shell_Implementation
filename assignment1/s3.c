#include "s3.h"

//Builds the prompt from the current working directory, e.g. [/home/nick/s3 s3]$
void construct_shell_prompt(char shell_prompt[])
{
    char cwd[MAX_PROMPT_LEN - 7];
    if (getcwd(cwd, sizeof(cwd)) != NULL) {
        snprintf(shell_prompt, MAX_PROMPT_LEN, "[%s s3]$ ", cwd);
    } else {
        strcpy(shell_prompt, "[s3]$ ");   //fallback if getcwd fails
    }
}

//Prints a shell prompt and reads input from the user
void read_command_line(char line[])
{
    char shell_prompt[MAX_PROMPT_LEN];
    construct_shell_prompt(shell_prompt);
    printf("%s", shell_prompt);

    if (fgets(line, MAX_LINE, stdin) == NULL)
    {
        perror("fgets failed");
        exit(1);
    }
    //Remove newline (enter)
    line[strcspn(line, "\n")] = '\0';
}

///Initialises lwd with the current working directory
void init_lwd(char lwd[])
{
    if (getcwd(lwd, MAX_PROMPT_LEN - 6) == NULL) {
        perror("getcwd failed");
        lwd[0] = '\0';   // empty string if it fails
    }
}

///Returns 1 if the command line is a cd command
int is_cd(char line[])
{
    return strncmp(line, "cd", 2) == 0 && (line[2] == ' ' || line[2] == '\t' || line[2] == '\0');
}

///Built-in cd: handles cd, cd -, cd <dir> (including . and ..)
void run_cd(char *args[], int argsc, char lwd[])
{
    char *target;

    if (argsc > 2) {
        fprintf(stderr, "cd: too many arguments\n");
        return;
    }

    if (argsc == 1) {                         // plain "cd" goes home
        target = getenv("HOME");
        if (target == NULL) {
            fprintf(stderr, "cd: HOME not set\n");
            return;
        }
    } else if (strcmp(args[1], "-") == 0) {   // "cd -" goes to the previous folder
        target = lwd;
    } else {                                  // "cd folder", ".", ".."
        target = args[1];
    }

    //Remember where we are now, before moving
    char cwd[MAX_PROMPT_LEN - 6];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        perror("getcwd failed");
        return;
    }

    if (chdir(target) != 0) {
        perror("cd");          //e.g. "cd: No such file or directory"
        return;                //failed, so lwd stays as it was
    }

    strcpy(lwd, cwd);          //success: the old folder becomes the previous one
}

//returns 1 if the command contains a redirection operator (>, >> or <)
int command_with_redirection(char line[])
{
    if (strchr(line, '>') != NULL || strchr(line, '<') != NULL) {
        return 1;
    }
    return 0;
}

///Returns the index of the redirection operator in args, or -1 if none
int find_redirection(char *args[], int argsc)
{
    for (int i = 0; i < argsc; i++) {
        if (strcmp(args[i], ">") == 0 ||
            strcmp(args[i], "<") == 0 ||
            strcmp(args[i], ">>") == 0) {
            return i;
        }
    }
    return -1;
}

//Launch related functions
void child(char *args[], int argsc)
{
    execvp(args[ARG_PROGNAME], args);
    perror("exec failed");
    exit(1);
}

//Child: send stdout into filename (truncate for >, append for >>), then exec
void child_with_output_redirected(char *args[], char *filename, int append)
{
    int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
    int fd = open(filename, flags, 0644);
    if (fd < 0) {
        perror(filename);
        exit(1);
    }
    dup2(fd, STDOUT_FILENO);   // fd 1 now points at the file
    close(fd);                 // the spare copy isn't needed
    execvp(args[ARG_PROGNAME], args);
    perror("exec failed");
    exit(1);
}

//Child: read stdin from filename, then exec
void child_with_input_redirected(char *args[], char *filename)
{
    int fd = open(filename, O_RDONLY);
    if (fd < 0) {
        perror(filename);
        exit(1);
    }
    dup2(fd, STDIN_FILENO);    // fd 0 now reads from the file
    close(fd);
    execvp(args[ARG_PROGNAME], args);
    perror("exec failed");
    exit(1);
}

void launch_program(char *args[], int argsc, int in_fd, int out[])
{
    //checks for if we need to exit immediately
    //either nothing typed or 'exit' typed
    if (argsc == 0) {
        return;
    }

    if (strcmp(args[0], "exit") == 0) {
        exit(0);
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork failed");
    }
    else if (pid == 0) {
        connect_pipes(in_fd, out);
        child(args, argsc);
    }
}

void launch_program_with_redirection(char *args[], int argsc, int in_fd, int out[])
{
     int pos = find_redirection(args, argsc);

    //Need an operator, a command before it, and a filename after it
    if (pos == -1 || pos == 0 || pos + 1 >= argsc) {
        fprintf(stderr, "s3: invalid redirection\n");
        return;
    }

    char *op = args[pos];          // ">", ">>" or "<"
    char *filename = args[pos + 1];
    args[pos] = NULL;              //cut the command off at the operator

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork failed");
    } else if (pid == 0) {
        connect_pipes(in_fd, out);
        if (strcmp(op, "<") == 0) {
            child_with_input_redirected(args, filename);
        } 
        else{
            int append = (strcmp(op, ">>") == 0);
            child_with_output_redirected(args, filename, append);
        }
    }
}
//Returns 1 if the command line contains a pipe
int command_with_pipes(char line[])
{
    return strchr(line, '|') != NULL;
}

//Child: connect stdin/stdout to pipe ends (if any) and close the spare copies
void connect_pipes(int in_fd, int out[])
{
    if (in_fd != STDIN_FILENO) {      // read from the previous pipe
        dup2(in_fd, STDIN_FILENO);
        close(in_fd);
    }
    if (out != NULL) {                // write into the next pipe
        dup2(out[1], STDOUT_FILENO);
        close(out[0]);                // this child doesn't read from its own pipe
        close(out[1]);
    }
}

///Runs a pipeline such as: cmd1 | cmd2 | ... | cmdN
void launch_pipeline(char line[])
{
    char *cmds[MAX_ARGS];
    int ncmds = split_function(line, cmds,'|');
    char *args[MAX_ARGS];
    int argsc;
    int in_fd = STDIN_FILENO;         // first command reads from the terminal

    for (int i = 0; i < ncmds; i++) {
        int pipefd[2];
        int *out = NULL;              // last command writes to the terminal

        if (i < ncmds - 1) {          // every command except the last gets a pipe
            if (pipe(pipefd) < 0) {
                perror("pipe failed");
                break;
            }
            out = pipefd;
        }

        // check for < > >> before parse_command chops up the string
        int redirect = command_with_redirection(cmds[i]);
        parse_command(cmds[i], args, &argsc);

        if (redirect) {
            launch_program_with_redirection(args, argsc, in_fd, out);
        } else {
            launch_program(args, argsc, in_fd, out);
        }

        // Parent: close the ends it no longer needs
        if (in_fd != STDIN_FILENO) {
            close(in_fd);             // previous pipe's read end is now the child's
        }
        if (out != NULL) {
            close(pipefd[1]);         // parent never writes into the pipe
            in_fd = pipefd[0];        // next command reads from this pipe
        }
    }

    if (in_fd != STDIN_FILENO) {
        close(in_fd);                 // tidy up if we stopped early
    }

    while (wait(NULL) > 0)            // reap every child in the pipeline
        ;
}

int split_function(char line[], char *commands[], char type){
    int command_num = 0;
    int depth = 0;
    char *start = line;
    char *p = line;
    char quote = '\0';

    while (*p != '\0'){
        if (quote == '\0'){
            if (*p == '"' || *p == '\''){
                quote = *p;
            }
            else if (*p == '('){
                depth++;
            }
            else if(*p == ')'){
                depth--;
            }
            else if (*p == type && depth == 0){
                *p = '\0';
                while (*start == ' ' || *start == '\t'){
                    start++;
                }
                if (*start != '\0'){
                    if (command_num >= MAX_ARGS - 1){
                        fprintf(stderr, "Too many commands\n");
                        return -1;
                    }
                    commands[command_num++] = start;
                }
                start = p + 1;
            }
        }
        else if (*p == quote){
            quote = '\0';
        }
        p++;
    }

    if (quote != '\0'){
        fprintf(stderr, "Unmatched quotation mark\n");
        return -1;
    }
    while (*start == ' ' || *start == '\t'){
        start++;
    }
    if (*start != '\0'){
        if (command_num >= MAX_ARGS - 1){
            fprintf(stderr, "Too many commands\n");
            return -1;
        }
        commands[command_num++] = start;
    }
    commands[command_num] = NULL;
    return command_num;
}


void execute_batch(char line[MAX_LINE], char lwd[MAX_PROMPT_LEN-6]){
    char *commands[MAX_ARGS];
    int argsc;
    char *args[MAX_ARGS];
    char buffer[MAX_LINE];
    
    int command_num = split_function(line, commands,';');
    for (int i = 0; i < command_num; i++){
        strcpy(buffer, commands[i]);

        if(is_cd(buffer)){
            parse_command(buffer, args, &argsc);
            run_cd(args, argsc, lwd);
        }
        else if(command_with_pipes(buffer)){
            launch_pipeline(buffer);
        }
        else if(command_with_redirection(buffer)){
            //Command with redirection
           parse_command(buffer, args, &argsc);
           launch_program_with_redirection(args, argsc, STDIN_FILENO, NULL); 
           reap();
        }
        else{
           parse_command(buffer, args, &argsc);
           launch_program(args, argsc, STDIN_FILENO, NULL);   
           reap();
        }
    }
}

int detect_subshell(char line[]){
    char *p = line;
    while(*p == ' ' || *p == '\t'){
        p ++;
    }
    if (*p == '('){
        return 1;
    }
    return 0;
}

char *remove_blank(char line[]){
    while(*line == ' ' || *line == '\t'){
        line++;
    }
    char *end = line + strlen(line);
    while(end > line && (end[-1] == ' ' || end[-1] == '\t')){
        end--;
    }
    *end = '\0';
    return line;
}

void launch_pipeline_with_lwd(char line[], char lwd[]){
    char *cmds[MAX_ARGS];
    int ncmds = split_function(line, cmds, '|');
    if(ncmds <= 0){
        return;
    }

    int in_fd = STDIN_FILENO;

    for(int i = 0; i < ncmds; i++){
        int pipefd[2];
        int *out = NULL;

        if(i < ncmds - 1){
            if(pipe(pipefd) < 0){
                perror("pipe failed");
                break;
            }
            out = pipefd;
        }

        //A stage can be a normal command or an entire subshell.
        if(detect_subshell(cmds[i])){
            launch_subshell(cmds[i], lwd, in_fd, out);
        }
        else{
            launch_command(cmds[i], lwd, in_fd, out, 1);
        }

        //Parent closes its unused copies before starting the next stage.
        if(in_fd != STDIN_FILENO){
            close(in_fd);
            in_fd = STDIN_FILENO;
        }
        if(out != NULL){
            close(pipefd[1]);
            in_fd = pipefd[0];
        }
    }

    if(in_fd != STDIN_FILENO){
        close(in_fd);
    }

    //All stages have now been started. It is safe to wait for them.
    wait_for_children();
}

void launch_subshell(char line[], char lwd[], int in_fd, int out[]){
    line = remove_blank(line);

    char *end = line + strlen(line) - 1;
    *end = '\0';
    char *inside = remove_blank(line + 1);
    if(*inside == '\0'){
        fprintf(stderr, "s3: empty subshell\n");
        return;
    }

    pid_t pid = fork();
    if(pid < 0){
        perror("fork failed");
    }
    else if(pid == 0){
        connect_pipes(in_fd, out);
        execute_line(inside, lwd);
        _exit(0);
    }
}

void launch_command(char line[], char lwd[], int in_fd, int out[], int in_pipeline){
    char *args[MAX_ARGS];
    int argsc;
    int redirect_pos;

    parse_words(line, args, &argsc, &redirect_pos);
    if(argsc <= 0){
        return;
    }

    int cd = strcmp(args[0], "cd") == 0;
    int exit_command = strcmp(args[0], "exit") == 0;

    if(redirect_pos != -1 && (cd || exit_command)){
        fprintf(stderr, "s3: redirection of built-in commands is not supported\n");
        return;
    }

    if(cd || exit_command){
        if(in_pipeline){
            pid_t pid = fork();
            if(pid < 0){
                perror("fork failed");
                return;
            }
            if(pid == 0){
                connect_pipes(in_fd, out);
                if(cd){
                    run_cd(args, argsc, lwd);
                }
                _exit(0);
            }
        }
        else if(cd){
            run_cd(args, argsc, lwd);
        }
        else{
            exit(0);
        }
    }

    if(redirect_pos != -1){
        launch_redirection_at(args, argsc, in_fd, out, redirect_pos);
    }
    else{
        launch_program(args, argsc, in_fd, out);
    }
}

void parse_words(char line[], char *args[], int *argsc, int *redirect_pos){
    char *p = line;
    char *write = line;
    *argsc = 0;
    *redirect_pos = -1;

    while(*p != '\0'){
        while(*p == ' ' || *p == '\t'){
            p++;
        }

        if(*argsc >= MAX_ARGS - 1){
            fprintf(stderr, "s3: too many arguments\n");
            *argsc = -1;
            args[0] = NULL;
            return;
        }

        char *word = write;
        char quote = '\0';
        int quoted = 0;
        int unquoted_redirect = 0;

        while(*p != '\0'){
            if(quote == '\0' && (*p == ' ' || *p == '\t')){
                break;
            }
            if(*p == '\\' && quote != '\'' && p[1] != '\0'){
                //Inside double quotes, retain backslashes before ordinary letters.
                if(quote == '\0' || p[1] == '"' || p[1] == '\\' || p[1] == '$' || p[1] == '`'){
                    quoted = 1;
                    p++;
                    *write++ = *p++;
                    continue;
                }
            }
            if(quote == '\0' && (*p == '\'' || *p == '"')){
                quote = *p++;
                quoted = 1;
            }
            else if(quote != '\0' && *p == quote){
                quote = '\0';
                p++;
            }
            else{
                if(quote == '\0' && (*p == '<' || *p == '>')){
                    unquoted_redirect = 1;
                }
                *write++ = *p++;
            }
        }
        if(quote != '\0'){
            fprintf(stderr, "s3: unmatched quotation mark\n");
            *argsc = -1;
            args[0] = NULL;
            return;
        }
        //Advance the read pointer before inserting the terminator.
        while(*p == ' ' || *p == '\t'){
            p++;
        }
        *write++ = '\0';

        if(unquoted_redirect){
            if(quoted || *redirect_pos != -1 ||
               (strcmp(word, "<") != 0 && strcmp(word, ">") != 0 && strcmp(word, ">>") != 0)){
                //This shell supports only one separate redirection operator.
                *redirect_pos = -2;
            }
            else{
                *redirect_pos = *argsc;
            }
        }
        args[(*argsc)++] = word;
    }
    args[*argsc] = NULL;
}