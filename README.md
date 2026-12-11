# s3 — Software Systems Shell

ELEC50014 Software Systems, Assignment 1
Authors — Nicky Wang 02693948 and Honglin Zheng 02670962

A simple Unix-style shell written in C. It runs programs, handles input and output redirection, supports `cd` as a built-in, and connects commands with pipes.

## Building and running

All source files are in the same folder. From that folder, run

```bash
gcc *.c -o s3
./s3
```

The prompt shows the current working directory, for example

```
[/home/user/assignment1 s3]$
```

Type `exit` to leave the shell.

## Files

| File | Contents |
|---|---|
| `s3main.c` | `main` and the read–parse–run loop |
| `s3.h` | Includes, constants and function prototypes |
| `s3.c` | Implementation of all shell functions |

## Implemented features

### 1. Basic commands

Any program on the `PATH` can be run with its arguments, e.g. `ls -l`, `grep -n June txt/calendar.txt`. The shell forks a child, which calls `execvp`, and the parent waits for it to finish. If a command can't be found, an error is printed and the shell carries on. Empty input lines are ignored.

`exit` is a built-in, checked before forking, so the shell process itself terminates.

### 2. Redirection

| Operator | Behaviour |
|---|---|
| `>` | Writes stdout to a file, creating it or truncating it |
| `>>` | Appends stdout to a file, creating it if needed |
| `<` | Reads stdin from a file |

The file is opened in the child with `open`, then `dup2` points stdout (or stdin) at it before `execvp`. Invalid forms such as `ls >` or `> file` give an error instead of crashing. One redirection operator per command is supported.

### 3. `cd`

`cd` is a built-in, run in the shell process with `chdir`, because a child changing directory would not affect the shell.

| Command | Effect |
|---|---|
| `cd dir` | Changes to `dir` (including `.` and `..`) |
| `cd` | Changes to the home directory (`$HOME`) |
| `cd -` | Changes to the previous directory |

The previous directory is stored in `lwd` in `main` and only updated when `chdir` succeeds. The prompt is rebuilt with `getcwd` before every command.

### 4. Pipes

Pipelines of any length are supported, e.g.

```bash
tr a-z A-Z < txt/phrases.txt | grep BURN | sort | wc -l
```

The line is split at each `|`, and the commands are launched left to right. The shell creates one pipe before forking each command except the last. Each child connects its stdin to the previous pipe's read end and its stdout to the next pipe's write end with `dup2`, then closes every pipe end it doesn't use. The parent also closes its copies, so each reader receives end-of-file correctly. Once all commands are launched, the shell waits for every child.

Redirection can be combined with pipes on any command. File redirection is applied after the pipe connections, so it takes priority, which means a `>` in the middle of a pipeline breaks the stream at that point, as described in the specification.

To reuse code, `launch_program` and `launch_program_with_redirection` take two extra parameters, `in_fd` and `out`. Non-piped commands pass `STDIN_FILENO` and `NULL`.

## Still to do

- [ ] 5. Batched commands with `;`
- [ ] 6. Subshells with `( … )`
- [ ] 7. Nested subshells
- [ ] Extensions

## Known limitations

- Arguments are split on spaces only, so the redirection and pipe operators must be surrounded by spaces (`ls > out.txt`, not `ls>out.txt`).
- Quotes are not interpreted, so `echo "hi there"` prints the quote marks.
- Wildcards such as `*.c` are not expanded.
- Only one redirection operator is supported per command.

## Testing

Tests need a `txt/` folder containing `phrases.txt` from the course website. Each feature was checked by running the same command in `s3` and in bash and comparing the output. Examples used include

```bash
ls > txt/folder_contents.txt
cal -y >> txt/calendar.txt
grep June < txt/calendar.txt
cd txt
cd -
cat txt/phrases.txt | sort > txt/phrases_sorted.txt
ps aux | grep python | sort -k 3 -nr | head
```
