#include "s3.h"

char shell_path[MAX_PATH_LEN];

//stores absolute path so subshells find it after a cd
void init_shell_path(char *argv0){
    if (realpath(argv0, shell_path) == NULL) {
        strncpy(shell_path, argv0, MAX_PATH_LEN - 1);
        shell_path[MAX_PATH_LEN - 1] = '\0';
    }
}

void construct_shell_prompt(char shell_prompt[]){
    char cwd[MAX_PATH_LEN];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        strcpy(shell_prompt, "[s3]$ ");   //fallback if getcwd fails
        return;
    }

    int room = MAX_PROMPT_LEN - 8;
    int len = (int)strlen(cwd);
    if (len <= room) {
        snprintf(shell_prompt, MAX_PROMPT_LEN, "[%.*s s3]$ ", len, cwd);
    } else {
        int keep = room - 3;
        snprintf(shell_prompt, MAX_PROMPT_LEN, "[...%.*s s3]$ ", keep, cwd + len - keep);
    }
}

//1 while the shell is waiting at its prompt, 0 while a command runs
static volatile sig_atomic_t at_prompt = 0;

static char current_prompt[MAX_PROMPT_LEN];

void handle_sigint(int sig){
    (void)sig;
    write(STDOUT_FILENO, "\n", 1);
    if (at_prompt) {
        write(STDOUT_FILENO, current_prompt, strlen(current_prompt));
    }
}

void setup_signals(void){
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;   //restart fgets/waitpid instead of failing
    if (sigaction(SIGINT, &sa, NULL) < 0) {
        perror("sigaction failed");
    }
    if (sigaction(SIGQUIT, &sa, NULL) < 0) {   //Ctrl+\ : same treatment as Ctrl+C
        perror("sigaction failed");
    }

}

void read_command_line(char line[]){
    construct_shell_prompt(current_prompt);
    printf("%s", current_prompt);
    fflush(stdout);

    at_prompt = 1;
    char *result = fgets(line, MAX_LINE, stdin);
    at_prompt = 0;

    if (result == NULL)
    {
        if (feof(stdin)) {   //Ctrl+D or end of input: leave quietly
            printf("\n");
            exit(0);
        }
        perror("fgets failed");
        exit(1);
    }
    //if fgets stopped before the newline, the line may be longer than the buffer
    char *newline = strchr(line, '\n');
    if (newline != NULL) {
        *newline = '\0';          //normal case: remove the newline (enter)
    }
    else if (!feof(stdin)) {
        int c = getchar();
        if (c != '\n' && c != EOF) {
            //too long: throw away the rest of the line so none of it runs
            while (c != '\n' && c != EOF) {
                c = getchar();
            }
            fprintf(stderr, "s3: line too long (maximum %d characters)\n", MAX_LINE - 1);
            line[0] = '\0';
        }
    }
}

///initialises lwd with the current working directory
void init_lwd(char lwd[]){
    if (getcwd(lwd, MAX_PATH_LEN) == NULL) {
        perror("getcwd failed");
        lwd[0] = '\0';   // empty string if it fails
    }
}

void parse_words(char line[], char *args[], int *argsc, int *redirect_pos, int has_glob[]){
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
        int wildcard = 0;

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
                if(quote == '\0' && (*p == '*' || *p == '?' || *p == '[')){
                    wildcard = 1;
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
        while(*p == ' ' || *p == '\t'){
            p++;
        }
        *write++ = '\0';

        if(unquoted_redirect){
            if(quoted || *redirect_pos != -1 ||
               (strcmp(word, "<") != 0 && strcmp(word, ">") != 0 && strcmp(word, ">>") != 0)){
                *redirect_pos = -2;
            }
            else{
                *redirect_pos = *argsc;
            }
        }
        has_glob[*argsc] = wildcard;
        args[(*argsc)++] = word;
    }
    args[*argsc] = NULL;
}

void run_cd(char *args[], int argsc, char lwd[]){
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
    char cwd[MAX_PATH_LEN];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        perror("getcwd failed");
        return;
    }

    if (chdir(target) != 0) {
        perror("cd");
        return;
    }

    strcpy(lwd, cwd);          //the old folder becomes the previous one
}

char *find_top_level(char line[], char type){
    int depth = 0;
    char quote = '\0';

    for(char *p = line; *p != '\0'; p++){
        if(*p == '\\' && quote != '\'' && p[1] != '\0'){
            p++;
            continue;
        }
        if(quote != '\0'){
            if(*p == quote){
                quote = '\0';
            }
        }
        else if(*p == '\'' || *p == '"'){
            quote = *p;
        }
        else if(*p == '('){
            depth++;
        }
        else if(*p == ')'){
            depth--;
        }
        else if(depth == 0 && *p == type){
            return p;
        }
    }
    return NULL;
}


//launch related functions
void child(char *args[]){
    execvp(args[ARG_PROGNAME], args);
    perror("exec failed");
    _exit(1);
}

//send stdout into filename, then exec
void child_with_output_redirected(char *args[], char *filename, int append){
    int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
    int fd = open(filename, flags, 0644);
    if (fd < 0) {
        perror(filename);
        _exit(1);
    }
    dup2(fd, STDOUT_FILENO);   // fd 1 now points at the file
    close(fd);                 // the spare copy isn't needed
    execvp(args[ARG_PROGNAME], args);
    perror("exec failed");
    _exit(1);
}

//read stdin from filename, then exec
void child_with_input_redirected(char *args[], char *filename){
    int fd = open(filename, O_RDONLY);
    if (fd < 0) {
        perror(filename);
        _exit(1);
    }
    dup2(fd, STDIN_FILENO);    // fd 0 now reads from the file
    close(fd);
    execvp(args[ARG_PROGNAME], args);
    perror("exec failed");
    _exit(1);
}

void launch_program(char *args[], int argsc, int in_fd, int out[]){
    if (argsc == 0) {
        return;
    }

    fflush(stdout);   //so pending output is not copied into the child
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork failed");
    }
    else if (pid == 0) {
        connect_pipes(in_fd, out);
        child(args);
    }
}

void launch_program_with_redirection(char *args[], int argsc, int in_fd, int out[], int pos){
    //if we find unsupport or invalid commands
    if (pos < 1 || pos + 2 != argsc){
        fprintf(stderr, "s3: invalid redirection\n");
        return;
    }

    char *op = args[pos];          // ">", ">>" or "<"
    char *filename = args[pos + 1];
    args[pos] = NULL;              //cut the command off at the operator

    fflush(stdout);   //so pending output is not copied into the child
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
//returns 1 if the command line contains a pipe
int command_with_pipes(char line[]){
    return find_top_level(line, '|') != NULL;
}

//connect stdin/stdout to pipe ends and close the spare copies
void connect_pipes(int in_fd, int out[]){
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

int split_function(char line[], char *commands[], char type){
    int command_num = 0;
    int depth = 0;
    char *start = line;
    char *p = line;
    char quote = '\0';

    while (*p != '\0'){
        if(*p == '\\' && quote != '\'' && p[1] != '\0'){
            p += 2;
            continue;
        }
        if (quote == '\0'){
            if (*p == '"' || *p == '\''){
                quote = *p;
            }
            else if (*p == '('){
                depth++;
            }
            else if(*p == ')'){
                depth--;
                if (depth < 0){
                    fprintf(stderr, "s3: unmatched parentheses\n");
                    return -1;
                }
            }
            else if (*p == type && depth == 0){
                *p = '\0';
                while (*start == ' ' || *start == '\t'){
                    start++;
                }

                if(*start == '\0'){
                    fprintf(stderr, "s3: empty command\n");
                    return -1;
                }

                if (command_num >= MAX_CMDS - 1){
                    fprintf(stderr, "s3: too many commands\n");
                    return -1;
                }

                commands[command_num++] = start;
                start = p + 1;
            }
        }
        else if (*p == quote){
            quote = '\0';
        }
        p++;
    }

    if(depth != 0){
    fprintf(stderr, "s3: unmatched parentheses\n");
    return -1;
    }
    if (quote != '\0'){
        fprintf(stderr, "s3: unmatched quotation mark\n");
        return -1;
    }
    while (*start == ' ' || *start == '\t'){
        start++;
    }
    if (*start != '\0'){
        if (command_num >= MAX_CMDS - 1){
            fprintf(stderr, "s3: too many commands\n");
            return -1;
        }
        commands[command_num++] = start;
    }
    else if(type == '|' && command_num > 0){
        fprintf(stderr, "s3: missing command after pipe\n");
        return -1;
    }
    commands[command_num] = NULL;
    return command_num;
}


void execute_batch(char line[], char lwd[]){
    //check the whole line for syntax errors before running
    //so mistake later in the line stops whole thing from running
    char check[MAX_LINE];
    strncpy(check, line, MAX_LINE - 1);
    check[MAX_LINE - 1] = '\0';
    if (validate_line(check) != 0) {
        return;
    }
    char *commands[MAX_CMDS];
    int command_num = split_function(line, commands, ';');
    if(command_num < 0){
        return;
    }

    for(int i = 0; i < command_num; i++){
        if(command_with_pipes(commands[i])){
            launch_pipeline_with_lwd(commands[i], lwd);
        }
        else if(detect_subshell(commands[i])){
            launch_subshell(commands[i], lwd, STDIN_FILENO, NULL);
            wait_for_children();
        }
        else{
            launch_command(commands[i], lwd, STDIN_FILENO, NULL, 0);
            wait_for_children();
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

void wait_for_children(void){
    while(1){
        pid_t pid = waitpid(-1, NULL, 0);
        if(pid >= 0 || errno == EINTR){
            continue;
        }
        if(errno != ECHILD){
            perror("waitpid failed");
        }
        return;
    }
}

void launch_pipeline_with_lwd(char line[], char lwd[]){
    char *cmds[MAX_CMDS];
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

        //a stage can be a normal command or an entire subshell.
        if(detect_subshell(cmds[i])){
            launch_subshell(cmds[i], lwd, in_fd, out);
        }
        else{
            launch_command(cmds[i], lwd, in_fd, out, 1);
        }

        //parent closes its unused copies before starting the next stage.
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

    //all stages have now been started. It is safe to wait for them.
    wait_for_children();
}

void launch_subshell(char line[], char lwd[], int in_fd, int out[]){
    line = remove_blank(line);

    char *end = line + strlen(line) - 1;
    *end = '\0';
    char *inside = line + 1;
    if(*inside == '\0'){
        fprintf(stderr, "s3: empty subshell\n");
        return;
    }

    fflush(stdout);   //so pending output is not copied into the child
    pid_t pid = fork();
    if(pid < 0){
        perror("fork failed");
    }
    else if(pid == 0){
        connect_pipes(in_fd, out);
        //load new copy of s3 and give commands from inside the brackets
        //also pass the previous directory, so cd - inside the subshell works like bash
        char *sub_argv[] = {shell_path, "-c", inside, lwd, NULL};
        execvp(shell_path, sub_argv);
        perror("exec failed");
        _exit(1);
    }
}

///Parses a command, expands wildcards, runs it, then frees glob memory
void launch_command(char line[], char lwd[], int in_fd, int out[], int in_pipeline){
    char *args[MAX_ARGS];
    int has_glob[MAX_ARGS];
    int argsc;
    int redirect_pos;
    glob_t gl;
    memset(&gl, 0, sizeof(gl));   // so globfree is safe even if glob is never called

    parse_words(line, args, &argsc, &redirect_pos, has_glob);
    if(argsc <= 0){
        return;
    }

    if(expand_globs(args, &argsc, &redirect_pos, has_glob, &gl) == 0){
        dispatch_command(args, argsc, redirect_pos, lwd, in_fd, out, in_pipeline);
    }

    if(gl.gl_pathv != NULL){
        globfree(&gl);
    }
}

//Runs an already-parsed command: built-ins, redirection or a normal program
void dispatch_command(char *args[], int argsc, int redirect_pos, char lwd[], int in_fd, int out[], int in_pipeline){

    int cd = strcmp(args[0], "cd") == 0;
    int exit_command = strcmp(args[0], "exit") == 0;
    int history_command = strcmp(args[0], "history") == 0;

    if(redirect_pos != -1 && (cd || exit_command || history_command)){
        fprintf(stderr, "s3: redirection of built-in commands is not supported\n");
        return;
    }

    if(cd || exit_command || history_command){
        if(in_pipeline){
            fflush(stdout);   //so pending output is not copied into the child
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
                else if(history_command){
                    print_history();
                    fflush(stdout);
                }
                _exit(0);
            }
        }
        else if(cd){
            run_cd(args, argsc, lwd);
        }
        else if(history_command){
            print_history();
            fflush(stdout);
        }
        else{
            if(argsc > 2){
                fprintf(stderr, "s3: exit: too many arguments\n");
                return;
            }
            int code = 0;
            if(argsc == 2){
                char *end;
                errno = 0;
                long n = strtol(args[1], &end, 10);
                if(args[1][0] == '\0' || *end != '\0' || errno == ERANGE){
                    fprintf(stderr, "s3: exit: %s: numeric argument required\n", args[1]);
                    exit(2);
                }
                code = (int)(n & 0xFF);
            }
            exit(code);
        }
        return;
    }

    if(redirect_pos != -1){
        launch_program_with_redirection(args, argsc, in_fd, out, redirect_pos);
    }
    else{
        launch_program(args, argsc, in_fd, out);
    }
}

int expand_globs(char *args[], int *argsc, int *redirect_pos, int has_glob[], glob_t *gl){
    char *expanded[MAX_ARGS];
    int n = 0;
    int new_redirect = *redirect_pos;
    int used_glob = 0;

    for(int i = 0; i < *argsc; i++){
        if(i == *redirect_pos){
            new_redirect = n;
        }
        int before_redirect = (*redirect_pos < 0 || i < *redirect_pos);
        int is_target = (*redirect_pos >= 0 && i == *redirect_pos + 1);

        if(has_glob[i] && (before_redirect || is_target)){
            size_t start = used_glob ? gl->gl_pathc : 0;
            int flags = GLOB_NOCHECK | (used_glob ? GLOB_APPEND : 0);
            if(glob(args[i], flags, NULL, gl) != 0){
                fprintf(stderr, "s3: could not expand %s\n", args[i]);
                return -1;
            }
            used_glob = 1;
            if(is_target && gl->gl_pathc - start > 1){
                fprintf(stderr, "s3: %s: ambiguous redirect\n", args[i]);
                return -1;
            }
            for(size_t j = start; j < gl->gl_pathc; j++){
                if(n >= MAX_ARGS - 1){
                    fprintf(stderr, "s3: too many arguments\n");
                    return -1;
                }
                expanded[n++] = gl->gl_pathv[j];
            }
        }
        else{
            if(n >= MAX_ARGS - 1){
                fprintf(stderr, "s3: too many arguments\n");
                return -1;
            }
            expanded[n++] = args[i];
        }
    }

    for(int i = 0; i < n; i++){
        args[i] = expanded[i];
    }
    args[n] = NULL;
    *argsc = n;
    *redirect_pos = new_redirect;
    return 0;
}

//Past command lines
static char history[MAX_HISTORY][MAX_LINE];

//Total number of commands entered so far
static int history_count = 0;

//Saves a command line to the history
void add_history(const char line[]){
    const char *p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '\0') {
        return;
    }
    int slot = history_count % MAX_HISTORY;
    strncpy(history[slot], line, MAX_LINE - 1);
    history[slot][MAX_LINE - 1] = '\0';
    history_count++;
}

//Prints the stored history
void print_history(void){
    int first = (history_count > MAX_HISTORY) ? history_count - MAX_HISTORY : 0;
    for (int i = first; i < history_count; i++) {
        printf("%5d  %s\n", i + 1, history[i % MAX_HISTORY]);
    }
}

int expand_history(char line[]){
    char *p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '!') {
        return 0;
    }

    int n;
    if (strcmp(p, "!!") == 0) {
        n = history_count;
    }
    else {
        char *end;
        long value = strtol(p + 1, &end, 10);
        //reject numbers outside the history before converting to int,
        //so a huge number can't wrap round to a valid one
        if (end == p + 1 || *end != '\0' || value > history_count || value < -history_count) {
            fprintf(stderr, "s3: %s: event not found\n", p);
            return -1;
        }
        n = (value < 0) ? history_count + (int)value + 1 : (int)value;
    }

    int oldest = (history_count > MAX_HISTORY) ? history_count - MAX_HISTORY + 1 : 1;
    if (n < oldest || n > history_count) {
        fprintf(stderr, "s3: %s: event not found\n", p);
        return -1;
    }

    strcpy(line, history[(n - 1) % MAX_HISTORY]);
    printf("%s\n", line);
    fflush(stdout);
    return 0;
}

///Checks a whole command line (batches, pipelines and subshells) for syntax
///errors without running anything. Works on a copy, because splitting and
///parsing modify the string. Returns 0 if valid, -1 after printing an error.
int validate_line(char line[]){
    char *parts[MAX_CMDS];
    int nparts = split_function(line, parts, ';');
    if (nparts < 0) {
        return -1;
    }

    for (int i = 0; i < nparts; i++) {
        char *stages[MAX_CMDS];
        int nstages = split_function(parts[i], stages, '|');
        if (nstages < 0) {
            return -1;
        }
        for (int j = 0; j < nstages; j++) {
            if (validate_command(stages[j]) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

//checks one command or subshell (no top-level ';' or '|') for syntax errors.
//returns 0 if valid, -1 after printing an error.
int validate_command(char cmd[]){
    if (detect_subshell(cmd)) {
        char *inner = remove_blank(cmd);
        char *close = matching_paren(inner);
        if (close == NULL || close[1] != '\0') {
            fprintf(stderr, "s3: syntax error: unexpected text after ')'\n");
            return -1;
        }
        *close = '\0';                        //drop the closing ')'
        inner++;                              //drop the opening '('
        if (*remove_blank(inner) == '\0') {
            fprintf(stderr, "s3: empty subshell\n");
            return -1;
        }
        return validate_line(inner);          //check inside the brackets too
    }

    if (find_unquoted(cmd, "&") != NULL) {
        fprintf(stderr, "s3: '&' and '&&' are not supported\n");
        return -1;
    }

    char *bracket = find_unquoted(cmd, "()");
    if (bracket != NULL) {
        fprintf(stderr, "s3: syntax error near unexpected '%c'\n", *bracket);
        return -1;
    }
    char *args[MAX_ARGS];
    int has_glob[MAX_ARGS];
    int argsc;
    int redirect_pos;
    parse_words(cmd, args, &argsc, &redirect_pos, has_glob);
    if (argsc < 0) {
        return -1;
    }
    if (redirect_pos == -1) {
        return 0;                             //no redirection to check
    }
    if (redirect_pos < 1 || redirect_pos + 2 != argsc) {
        fprintf(stderr, "s3: invalid redirection\n");
        return -1;
    }
    return 0;
}

///Returns a pointer to the first character of s that is in chars and is not
///inside quotes or escaped with a backslash, or NULL if there is none
char *find_unquoted(char s[], const char *chars){
    char quote = '\0';
    for (char *p = s; *p != '\0'; p++) {
        if (*p == '\\' && quote != '\'' && p[1] != '\0') {
            p++;                              //skip the escaped character
        }
        else if (quote != '\0') {
            if (*p == quote) {
                quote = '\0';
            }
        }
        else if (*p == '\'' || *p == '"') {
            quote = *p;
        }
        else if (strchr(chars, *p) != NULL) {
            return p;
        }
    }
    return NULL;
}

///Returns a pointer to the ')' that closes the '(' at s[0], ignoring brackets
///inside quotes or after a backslash, or NULL if it is never closed
char *matching_paren(char s[]){
    int depth = 0;
    char *p = s;
    while ((p = find_unquoted(p, "()")) != NULL) {
        depth += (*p == '(') ? 1 : -1;
        if (depth == 0) {
            return p;
        }
        p++;
    }
    return NULL;
}