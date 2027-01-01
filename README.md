# bark

[![CI](https://github.com/mikemadden42/bark/actions/workflows/ci.yml/badge.svg)](https://github.com/mikemadden42/bark/actions/workflows/ci.yml)

bark is a zsh-compatible command shell for Linux and macOS, written in
[Blood](https://github.com/anomalyco/blood) 0.0.30. You can use it as an
interactive login shell, with line editing, history, completion and job
control, or to run zsh scripts. All of the shell is Blood code except one
small C file of POSIX system calls, so it also serves as a large worked
example of a Blood program.

The name comes from the American blood ark (*Lunarca ovalis*), a small
saltwater clam of the Atlantic coast of the Americas.

bark is modelled on the zsh sources (`Src/` in
[zsh-users/zsh](https://github.com/zsh-users/zsh)); each module names the zsh
file it follows.

| bark            | zsh                            | what it does |
|-----------------|--------------------------------|--------------|
| `lex.blood`     | `lex.c`                        | word and quote scanning |
| `parse.blood`   | `parse.c`                      | the grammar, aliases, here-documents |
| `exec.blood`    | `exec.c`, `loop.c`             | pipelines, redirections, functions, loops, substitutions that run commands |
| `subst.blood`   | `subst.c`                      | parameter and command substitution, brace expansion, splitting, quote removal |
| `glob.blood`    | `glob.c`                       | filename generation, `**/`, glob qualifiers |
| `pattern.blood` | `pattern.c`                    | patterns, including EXTENDED_GLOB `^ ~ # ## (#i)` and `<n-m>` |
| `math.blood`    | `math.c`                       | integer and float arithmetic at zsh precedence |
| `cond.blood`    | `cond.c`, `builtin.c` (test)   | `[[ ... ]]`, `test`, `[` |
| `builtin.blood` | `builtin.c`                    | about 80 builtins |
| `jobs.blood`    | `jobs.c`, `signals.c`          | job control, the job table, signal names |
| `hist.blood`    | `hist.c`                       | history list and file, `!` history expansion |
| `prompt.blood`  | `prompt.c`                     | `%` prompt escapes, colours, `%(x.a.b)` |
| `zle.blood`     | `Zle/`                         | line editor, ^R search, kill ring, completion |
| `shell.blood`   | `params.c`, `options.c`        | parameters (scalars, arrays, associative arrays), options |
| `main.blood`    | `init.c`                       | arguments, startup files, the interactive loop |
| `sys.blood` + `native/bark_sys.c` | (libc)       | the POSIX layer: fork/exec, process groups, terminal, files |

## Build and run

    blood build -o bark
    ./bark                 # interactive
    ./bark -c 'echo $((6 * 7))'
    ./bark script.sh args

Options: `-c CMD`, `-i`, `-l`, `-s`, `-f` (no startup files), `-x`, `-e`,
`-o OPTION`, `--OPTION`, `--version`, `--help`.

## Startup files

These follow zsh's order, under bark names. `$BDOTDIR` plays the role of `$ZDOTDIR`.

| file             | read by |
|------------------|---------|
| `~/.barkenv`     | every shell, unless `-f` |
| `~/.barkprofile` | login shells |
| `~/.barkrc`      | interactive shells |
| `~/.barklogin`   | login shells |
| `~/.barklogout`  | login shells, at exit |

Interactive shells keep history in `~/.bark_history` (`HISTFILE`), with
`HISTSIZE` and `SAVEHIST` defaulting to 1000.

## Tests

    blood test             # unit tests: parser, patterns, arithmetic, expansion, history
    tests/compat.sh        # runs each case in tests/*.txt in zsh -f and bark -f and diffs the output
    make check             # blood check, blood lint, build, both of the above

CI (`.github/workflows/ci.yml`) runs `make check` on Linux x86_64, Linux
arm64 and macOS arm64, using the checksum-pinned Blood release archives, and
keeps each built `bark` binary as an artifact.

## Known gaps

- No MULTIOS (`cmd >a >b`, or `2>&1 >file | cat` writing to both destinations).
- No `$match`/`$mbegin` arrays for `=~`; `$MATCH`, `$MBEGIN` and `$MEND` are set.
- Completion is built in (commands, files, directories, variables, users,
  options, jobs). There is no compsys: `compinit`, `compdef`, `zstyle`,
  `bindkey` and `zle` are accepted and do nothing.
- `ulimit`/`limit` only print `unlimited`.
- No coprocesses, `zmodload` modules, `zftp` and the like.
