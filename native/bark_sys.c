// bark_sys.c — the thin POSIX layer under bark.
//
// zsh talks to the kernel directly from C (Src/exec.c, Src/jobs.c,
// Src/signals.c, Src/utils.c).  Blood can't pass bare `str` across the C ABI,
// so every call here takes (ptr, len) byte slices and copies paths into
// NUL-terminated stack buffers.  Failures are returned as negative errno.

#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <time.h>
#include <dirent.h>
#include <pwd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/utsname.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char **environ;

#define PATHBUF 4096

static int cpath(char *dst, const uint8_t *src, size_t len) {
    if (len >= PATHBUF) return -ENAMETOOLONG;
    memcpy(dst, src, len);
    dst[len] = 0;
    return 0;
}

/* ---------- processes ---------- */

int bark_fork(void) {
    pid_t p = fork();
    return p < 0 ? -errno : (int)p;
}

void bark_exit(int code) { _exit(code); }

static void default_signals(void) {
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    signal(SIGTTIN, SIG_DFL);
    signal(SIGTTOU, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
}

void bark_child_signals(void) { default_signals(); }

// Split a NUL-separated blob into a NULL-terminated vector.
static char **split_blob(const uint8_t *buf, size_t len) {
    size_t n = 0;
    for (size_t i = 0; i < len; i++) if (buf[i] == 0) n++;
    char **v = malloc((n + 2) * sizeof(char *));
    if (!v) return NULL;
    size_t k = 0, i = 0;
    while (i < len) {
        v[k++] = (char *)buf + i;
        while (i < len && buf[i]) i++;
        i++;
    }
    v[k] = NULL;
    return v;
}

// The running executable's path (for $BARK_SELF and scripts without #!).
int64_t bark_self_path(uint8_t *out, size_t len) {
    char buf[4096];
#ifdef __APPLE__
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return -1;
    char real[4096];
    if (realpath(buf, real)) strcpy(buf, real);
#else
    ssize_t r = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (r < 0) return -1;
    buf[r] = 0;
#endif
    size_t l = strlen(buf);
    if (l > len) return -1;
    memcpy(out, buf, l);
    return (int64_t)l;
}

// execve with argv/envp as NUL-separated blobs.  `path` is the resolved
// executable (bark does its own $PATH search, like zsh's execute()).
int bark_exec(const uint8_t *path, size_t plen, const uint8_t *argv, size_t alen,
              const uint8_t *envp, size_t elen) {
    char p[PATHBUF];
    if (cpath(p, path, plen) < 0) return -ENAMETOOLONG;
    // the blobs must end in NUL; the Blood side guarantees it.
    char **av = split_blob(argv, alen);
    char **ev = split_blob(envp, elen);
    if (!av || !ev) return -ENOMEM;
    default_signals();
    execve(p, av, ev);
    int e = errno;
    if (e == ENOEXEC) {
        // No #! line: run it as a bark script, as zsh does with sh.
        size_t n = 0;
        while (av[n]) n++;
        char **nv = malloc((n + 3) * sizeof(char *));
        if (nv) {
            char self[PATHBUF];
            const char *shell = "/bin/sh";
            const char *bp = getenv("BARK_SELF");
            for (size_t i = 0; ev[i]; i++)
                if (strncmp(ev[i], "BARK_SELF=", 10) == 0) bp = ev[i] + 10;
            if (bp && strlen(bp) < PATHBUF) { strcpy(self, bp); shell = self; }
            else {
                int64_t l = bark_self_path((uint8_t *)self, PATHBUF - 1);
                if (l > 0) { self[l] = 0; shell = self; }
            }
            nv[0] = (char *)shell;
            nv[1] = p;
            for (size_t i = 1; i <= n; i++) nv[i + 1] = av[i];
            execve(shell, nv, ev);
        }
    }
    return -e;
}

// waitpid; opts bit 1 = WNOHANG, bit 2 = WUNTRACED, bit 4 = WCONTINUED.
int bark_waitpid(int pid, int *status, int opts) {
    int o = 0;
    if (opts & 1) o |= WNOHANG;
    if (opts & 2) o |= WUNTRACED;
    if (opts & 4) o |= WCONTINUED;
    for (;;) {
        int r = waitpid(pid, status, o);
        if (r < 0 && errno == EINTR) continue;
        return r < 0 ? -errno : r;
    }
}

// Decode a wait status: kind 0 = exited, 1 = killed by signal, 2 = stopped,
// 3 = continued.  Returns the exit code or the signal number.
int bark_wdecode(int st, int *kind) {
    if (WIFEXITED(st)) { *kind = 0; return WEXITSTATUS(st); }
    if (WIFSIGNALED(st)) { *kind = 1; return WTERMSIG(st); }
    if (WIFSTOPPED(st)) { *kind = 2; return WSTOPSIG(st); }
#ifdef WIFCONTINUED
    if (WIFCONTINUED(st)) { *kind = 3; return 0; }
#endif
    *kind = 0;
    return 0;
}

int bark_getpid(void) { return (int)getpid(); }
int bark_getppid(void) { return (int)getppid(); }
int bark_getuid(void) { return (int)getuid(); }
int bark_geteuid(void) { return (int)geteuid(); }
int bark_getpgrp(void) { return (int)getpgrp(); }
int bark_setpgid(int pid, int pg) { return setpgid(pid, pg) < 0 ? -errno : 0; }
int bark_tcgetpgrp(int fd) { int r = tcgetpgrp(fd); return r < 0 ? -errno : r; }

int bark_tcsetpgrp(int fd, int pg) {
    // tcsetpgrp from a background process group raises SIGTTOU.
    void (*old)(int) = signal(SIGTTOU, SIG_IGN);
    int r = tcsetpgrp(fd, pg);
    int e = errno;
    signal(SIGTTOU, old);
    return r < 0 ? -e : 0;
}

int bark_kill(int pid, int sig) { return kill(pid, sig) < 0 ? -errno : 0; }

/* ---------- signals ---------- */

static volatile sig_atomic_t got_sigint = 0;
static volatile sig_atomic_t got_sigwinch = 0;
static volatile sig_atomic_t trapped[65];

static void on_sigint(int s) { (void)s; got_sigint = 1; }
static void on_sigwinch(int s) { (void)s; got_sigwinch = 1; }
static void on_trap(int s) { if (s > 0 && s < 65) trapped[s] = 1; }

void bark_init_signals(int interactive) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sigemptyset(&sa.sa_mask);
    if (interactive) {
        sa.sa_handler = on_sigint;
        sigaction(SIGINT, &sa, NULL);
        sa.sa_handler = on_sigwinch;
        sigaction(SIGWINCH, &sa, NULL);
        signal(SIGQUIT, SIG_IGN);
        signal(SIGTERM, SIG_IGN);
        signal(SIGTSTP, SIG_IGN);
        signal(SIGTTIN, SIG_IGN);
        signal(SIGTTOU, SIG_IGN);
    }
}

int bark_sigint_pending(void) { int r = got_sigint; got_sigint = 0; return r; }
int bark_sigwinch_pending(void) { int r = got_sigwinch; got_sigwinch = 0; return r; }

// trap: mode 0 = default, 1 = ignore, 2 = catch (bark runs the handler).
int bark_trap_signal(int sig, int mode) {
    if (sig <= 0 || sig >= 65) return -EINVAL;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = mode == 0 ? SIG_DFL : mode == 1 ? SIG_IGN : on_trap;
    return sigaction(sig, &sa, NULL) < 0 ? -errno : 0;
}

// Returns the next caught signal number, or 0.
int bark_trap_pending(void) {
    for (int i = 1; i < 65; i++) if (trapped[i]) { trapped[i] = 0; return i; }
    return 0;
}

/* ---------- file descriptors ---------- */

int bark_pipe(int *fds, size_t n) {
    if (n < 2) return -EINVAL;
    if (pipe(fds) < 0) return -errno;
    return 0;
}

int bark_dup(int fd) { int r = dup(fd); return r < 0 ? -errno : r; }
int bark_dup2(int a, int b) { int r = dup2(a, b); return r < 0 ? -errno : r; }
int bark_close(int fd) { return close(fd) < 0 ? -errno : 0; }

// Duplicate to a descriptor >= 10 with close-on-exec, for saving fds around
// builtin redirections (zsh's movefd()).
int bark_save_fd(int fd) {
    int r = fcntl(fd, F_DUPFD_CLOEXEC, 10);
    return r < 0 ? -errno : r;
}

int bark_set_cloexec(int fd) {
    return fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 ? -errno : 0;
}

int bark_fd_valid(int fd) { return fcntl(fd, F_GETFD) >= 0 ? 1 : 0; }

// mode: 0 read, 1 write+trunc, 2 append, 3 read/write, 4 write excl (noclobber)
int bark_open(const uint8_t *path, size_t len, int mode, int perm) {
    char p[PATHBUF];
    if (cpath(p, path, len) < 0) return -ENAMETOOLONG;
    int fl;
    switch (mode) {
    case 0: fl = O_RDONLY; break;
    case 1: fl = O_WRONLY | O_CREAT | O_TRUNC; break;
    case 2: fl = O_WRONLY | O_CREAT | O_APPEND; break;
    case 3: fl = O_RDWR | O_CREAT; break;
    case 4: fl = O_WRONLY | O_CREAT | O_EXCL; break;
    default: return -EINVAL;
    }
    int r;
    do { r = open(p, fl, perm); } while (r < 0 && errno == EINTR);
    return r < 0 ? -errno : r;
}

int64_t bark_read(int fd, uint8_t *buf, size_t len) {
    for (;;) {
        ssize_t r = read(fd, buf, len);
        if (r < 0 && errno == EINTR) {
            if (got_sigint) return -EINTR;
            continue;
        }
        return r < 0 ? -errno : (int64_t)r;
    }
}

// read() that returns -EINTR on any signal, for the line editor.
int64_t bark_read_intr(int fd, uint8_t *buf, size_t len) {
    ssize_t r = read(fd, buf, len);
    return r < 0 ? -errno : (int64_t)r;
}

int64_t bark_write(int fd, const uint8_t *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t r = write(fd, buf + off, len - off);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        off += (size_t)r;
    }
    return (int64_t)off;
}

int bark_isatty(int fd) { return isatty(fd); }

int bark_mkstemp(uint8_t *out, size_t len) {
    const char *t = getenv("TMPDIR");
    if (!t || !*t) t = "/tmp";
    char p[PATHBUF];
    int n = snprintf(p, sizeof p, "%s%sbark-XXXXXX", t, t[strlen(t) - 1] == '/' ? "" : "/");
    if (n < 0 || (size_t)n >= sizeof p) return -ENAMETOOLONG;
    int fd = mkstemp(p);
    if (fd < 0) return -errno;
    size_t pl = strlen(p);
    if (pl > len) pl = len;
    memcpy(out, p, pl);
    return fd;
}

int bark_unlink(const uint8_t *path, size_t len) {
    char p[PATHBUF];
    if (cpath(p, path, len) < 0) return -ENAMETOOLONG;
    return unlink(p) < 0 ? -errno : 0;
}

/* ---------- filesystem ---------- */

int bark_chdir(const uint8_t *path, size_t len) {
    char p[PATHBUF];
    if (cpath(p, path, len) < 0) return -ENAMETOOLONG;
    return chdir(p) < 0 ? -errno : 0;
}

int64_t bark_getcwd(uint8_t *buf, size_t len) {
    char p[PATHBUF];
    if (!getcwd(p, sizeof p)) return -errno;
    size_t n = strlen(p);
    if (n > len) return -ERANGE;
    memcpy(buf, p, n);
    return (int64_t)n;
}

// out: [0]=mode [1]=size [2]=mtime [3]=uid [4]=ino [5]=dev [6]=nlink [7]=gid
int bark_stat(const uint8_t *path, size_t len, int follow, int64_t *out, size_t n) {
    char p[PATHBUF];
    if (cpath(p, path, len) < 0) return -ENAMETOOLONG;
    struct stat st;
    int r = follow ? stat(p, &st) : lstat(p, &st);
    if (r < 0) return -errno;
    int64_t v[8] = { st.st_mode, st.st_size, st.st_mtime, st.st_uid,
                     (int64_t)st.st_ino, (int64_t)st.st_dev, st.st_nlink, st.st_gid };
    for (size_t i = 0; i < n && i < 8; i++) out[i] = v[i];
    return 0;
}

int bark_access(const uint8_t *path, size_t len, int mode) {
    char p[PATHBUF];
    if (cpath(p, path, len) < 0) return -ENAMETOOLONG;
    return access(p, mode) < 0 ? -errno : 0;
}

uint64_t bark_opendir(const uint8_t *path, size_t len) {
    char p[PATHBUF];
    if (cpath(p, path, len) < 0) return 0;
    DIR *d = opendir(len ? p : ".");
    return (uint64_t)(uintptr_t)d;
}

// Returns the length of the next entry's name, or -1 at the end.
int bark_readdir(uint64_t h, uint8_t *buf, size_t len) {
    DIR *d = (DIR *)(uintptr_t)h;
    if (!d) return -1;
    struct dirent *e = readdir(d);
    if (!e) return -1;
    size_t n = strlen(e->d_name);
    if (n > len) n = len;
    memcpy(buf, e->d_name, n);
    return (int)n;
}

void bark_closedir(uint64_t h) {
    DIR *d = (DIR *)(uintptr_t)h;
    if (d) closedir(d);
}

int bark_umask(int m) { return (int)umask((mode_t)m); }

/* ---------- environment, users, time ---------- */

// Writes every environ entry, NUL-separated.  Returns the total size needed.
int64_t bark_environ(uint8_t *buf, size_t len) {
    size_t off = 0;
    for (char **e = environ; *e; e++) {
        size_t n = strlen(*e) + 1;
        if (off + n <= len) memcpy(buf + off, *e, n);
        off += n;
    }
    return (int64_t)off;
}

int64_t bark_gethostname(uint8_t *buf, size_t len) {
    char h[256];
    if (gethostname(h, sizeof h) < 0) return -errno;
    h[255] = 0;
    size_t n = strlen(h);
    if (n > len) n = len;
    memcpy(buf, h, n);
    return (int64_t)n;
}

// Home directory of `name`, or of the current user when name is empty.
int64_t bark_user_home(const uint8_t *name, size_t nlen, uint8_t *out, size_t olen) {
    char nm[256];
    struct passwd *pw;
    if (nlen == 0) pw = getpwuid(getuid());
    else {
        if (nlen >= sizeof nm) return -ENAMETOOLONG;
        memcpy(nm, name, nlen);
        nm[nlen] = 0;
        pw = getpwnam(nm);
    }
    if (!pw || !pw->pw_dir) return -ENOENT;
    size_t n = strlen(pw->pw_dir);
    if (n > olen) n = olen;
    memcpy(out, pw->pw_dir, n);
    return (int64_t)n;
}

int64_t bark_user_name(uint8_t *out, size_t olen) {
    struct passwd *pw = getpwuid(geteuid());
    if (!pw) return -ENOENT;
    size_t n = strlen(pw->pw_name);
    if (n > olen) n = olen;
    memcpy(out, pw->pw_name, n);
    return (int64_t)n;
}

int64_t bark_time(void) { return (int64_t)time(NULL); }

int64_t bark_clock_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int64_t bark_strftime(const uint8_t *fmt, size_t flen, int64_t t, uint8_t *out, size_t olen) {
    char f[256];
    if (flen >= sizeof f) return -ENAMETOOLONG;
    memcpy(f, fmt, flen);
    f[flen] = 0;
    time_t tt = (time_t)t;
    struct tm tm;
    localtime_r(&tt, &tm);
    char buf[512];
    size_t n = strftime(buf, sizeof buf, f, &tm);
    if (n > olen) n = olen;
    memcpy(out, buf, n);
    return (int64_t)n;
}

// Children's user and system CPU time in microseconds.
void bark_child_times(int64_t *out, size_t n) {
    struct rusage ru;
    getrusage(RUSAGE_CHILDREN, &ru);
    if (n >= 2) {
        out[0] = (int64_t)ru.ru_utime.tv_sec * 1000000 + ru.ru_utime.tv_usec;
        out[1] = (int64_t)ru.ru_stime.tv_sec * 1000000 + ru.ru_stime.tv_usec;
    }
}

#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
int64_t bark_random(void) { return (int64_t)arc4random(); }
#else
// arc4random is only in glibc 2.36+; seed random() once instead.
int64_t bark_random(void) {
    static int seeded;
    if (!seeded) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        srandom((unsigned)(tv.tv_sec ^ tv.tv_usec ^ ((unsigned)getpid() << 16)));
        seeded = 1;
    }
    return (int64_t)random();
}
#endif

// uname -m: the machine architecture, for $MACHTYPE.
int64_t bark_machine(uint8_t *out, size_t len) {
    struct utsname u;
    if (uname(&u) < 0) return -1;
    size_t l = strlen(u.machine);
    if (l > len) return -1;
    memcpy(out, u.machine, l);
    return (int64_t)l;
}

int64_t bark_strerror(int err, uint8_t *out, size_t olen) {
    const char *s = strerror(err);
    size_t n = strlen(s);
    if (n > olen) n = olen;
    memcpy(out, s, n);
    // zsh lowercases the first letter of system messages
    if (n > 0 && out[0] >= 'A' && out[0] <= 'Z' && !(n > 1 && out[1] >= 'A' && out[1] <= 'Z'))
        out[0] = (uint8_t)(out[0] - 'A' + 'a');
    return (int64_t)n;
}

/* ---------- terminal ---------- */

static struct termios saved_tio;
static int have_saved = 0;

int bark_raw_mode(int on) {
    if (on) {
        struct termios t;
        if (tcgetattr(0, &t) < 0) return -errno;
        if (!have_saved) { saved_tio = t; have_saved = 1; }
        saved_tio = t;
        t.c_lflag &= ~(ICANON | ECHO | IEXTEN | ISIG);
        t.c_iflag &= ~(IXON | ICRNL | INLCR);
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        if (tcsetattr(0, TCSADRAIN, &t) < 0) return -errno;
        return 0;
    }
    if (have_saved && tcsetattr(0, TCSADRAIN, &saved_tio) < 0) return -errno;
    return 0;
}

int bark_term_width(void) {
    struct winsize w;
    if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_col > 0) return w.ws_col;
    if (ioctl(0, TIOCGWINSZ, &w) == 0 && w.ws_col > 0) return w.ws_col;
    return 80;
}

int bark_term_height(void) {
    struct winsize w;
    if (ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_row > 0) return w.ws_row;
    return 24;
}

// Poll fd 0 for input for up to `ms` milliseconds; 1 when readable.
int bark_input_ready(int ms) {
    fd_set s;
    FD_ZERO(&s);
    FD_SET(0, &s);
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    int r = select(1, &s, NULL, NULL, &tv);
    return r > 0 ? 1 : 0;
}

// Turn terminal echo off (0) or back on (1), for read -s.
int bark_echo_mode(int on) {
    struct termios t;
    if (tcgetattr(0, &t) < 0) return -errno;
    if (on) t.c_lflag |= ECHO; else t.c_lflag &= ~ECHO;
    return tcsetattr(0, TCSADRAIN, &t) < 0 ? -errno : 0;
}

// Read one byte from fd with a timeout in milliseconds (-1: no timeout).
// Returns 1 with the byte, 0 at EOF, -ETIMEDOUT on timeout, or -errno.
int bark_read_byte_timeout(int fd, uint8_t *out, size_t n, int ms) {
    if (n < 1) return -EINVAL;
    if (ms >= 0) {
        fd_set s;
        FD_ZERO(&s);
        FD_SET(fd, &s);
        struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
        int r = select(fd + 1, &s, NULL, NULL, &tv);
        if (r == 0) return -ETIMEDOUT;
        if (r < 0) return -errno;
    }
    ssize_t r = read(fd, out, 1);
    if (r < 0) return -errno;
    return (int)r;
}
