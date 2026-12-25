#include <asm-generic/ioctls.h>
#define _GNU_SOURCE

#include <stdio.h>

#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <errno.h>
#include <string.h>
#include <limits.h>

#include <unistd.h>
#include <signal.h>
#include <fcntl.h>

#define LENGTH(X) (sizeof(X) / sizeof((X)[0]))

#define C_GREEN  "\033[32;01m"
#define C_RED    "\033[31;01m"
#define C_BLUE   "\033[34;01m"
#define C_RESET  "\033[0m"

#define VFS_SAFE (MS_NOSUID | MS_NODEV | MS_NOEXEC)

int 
GetTerminalSize()
{
    struct winsize WINDOW;
    if ( ioctl(STDOUT_FILENO, TIOCGWINSZ, &WINDOW) == 0 && WINDOW.ws_col > 0)
    {
        return WINDOW.ws_col;
    }
    return 80;
}

void 
LogEnd(int level)
{
    int cols = GetTerminalSize();
    int target = cols - 6;
    printf("\033[%dG", target);
    if (level == 0 )
    {
        printf(C_BLUE "[" C_GREEN " ok " C_BLUE "]" C_RESET "\n");
    } else { printf(C_BLUE "[" C_RED " !! " C_BLUE "]" C_RESET "\n"); }
}

void 
TextLog(int level, int err, const char * msg, const char * dlc)
{
    printf(" " C_GREEN "*" C_RESET " %s: %s %s ...",msg,dlc,strerror(err));
    LogEnd(level);
}

void 
SETSIG(sigset_t * const set)
{
    sigemptyset(set);
    sigaddset(set, SIGCHLD);
    sigaddset(set, SIGTERM);
    sigaddset(set, SIGINT);
    sigaddset(set, SIGUSR1);
    sigaddset(set, SIGUSR2);
    sigprocmask(SIG_BLOCK, set, NULL);
}

void
mount_vfs(const char * name, const char * dir, const char * filesystem, unsigned long rights)
{
    mkdir(dir, 0755);

    if (mount(name, dir, filesystem, rights, NULL ) < 0 && errno != EBUSY)
    {
        TextLog(1, errno, "Failed to mount", dir);
    }

    TextLog(0, errno, "Mounting successful: ", dir);
}

void
mount_allvfs()
{
    struct vfs_entry {
        const char *src;
        const char *target;
        const char *fstype;
        unsigned long flags;
    };

    static const struct vfs_entry vfs_table[] = {
        { "proc",     "/proc",          "proc",     VFS_SAFE },
        { "sysfs",    "/sys",           "sysfs",    VFS_SAFE },
        { "cgroup2",  "/sys/fs/cgroup", "cgroup2",  0 },
        { "devtmpfs", "/dev",           "devtmpfs", MS_NOSUID },
        { "devpts",   "/dev/pts",       "devpts",   MS_NOSUID | MS_NOEXEC },
        { "tmpfs",    "/run",           "tmpfs",    MS_NOSUID | MS_NODEV },
        { "tmpfs",    "/tmp",           "tmpfs",    MS_NOSUID | MS_NODEV },
    };

    mount(NULL, "/", NULL, MS_REMOUNT, NULL);

    for (int idx = 0; idx < LENGTH(vfs_table); idx++)
    {
        mount_vfs(vfs_table[idx].src, vfs_table[idx].target, vfs_table[idx].fstype, vfs_table[idx].flags);
    }
}

void 
change_hn(void)
{
    char BUF[HOST_NAME_MAX]; 
    int fd = open("/etc/hostname", O_RDONLY);
    if (fd < 0) { close(fd); sethostname("local", 5); TextLog(1, errno, "Failed to read ", NULL); }
    ssize_t bytes;

    while ((bytes = read(fd, BUF, sizeof(BUF) )) > 0)
    {
        if (bytes == -1)
        {
            if (errno == EINTR) { continue; }
        }

        break;
    }

    close(fd);
    
    if (bytes == 0) { TextLog(1, errno, "It looks like it’s empty", "/etc/hostname"); sethostname("local", 5); }

    if (bytes > 0 && BUF[bytes - 1] == '\n')
    {
        BUF[bytes - 1] = '\0';   
        bytes--;
    }

    sethostname(BUF, bytes);
}


pid_t 
spawn(const char * executable, char * const  args[])
{
    pid_t pid = fork();
    if ( pid == 0 )
    {
        setsid();
        int fd = open("/dev/console", O_RDWR);

        if (fd >= 0)
        {
            ioctl(fd, TIOCSCTTY, 1);
            for (int idx = 0; idx < 3; idx++) { dup2(fd, idx); }

            if ( fd > 2) {  close(fd); }
        }

        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, NULL);
        execv(executable, args);
        _exit(127);
    }
    return pid; 
}

pid_t  
load_programs()
{
    char *const dbus_argv[]    = { "/usr/bin/dbus-daemon", "--system", "--fork", NULL };
    char *const elogind_argv[] = { "/usr/lib/elogind/elogind", "--daemon", NULL };
    char *const ip_argv[]   = { "/bin/ip", "link", "set", "lo", "up", NULL };
    char *const dhcp_argv[] = { "/sbin/dhcpcd", "-b", NULL };
    char *const agetty_argv[] = {
        "/sbin/agetty",
        "--noclear",
        "38400",
        "tty1",
        "linux",
        NULL
    };
    char *const luckyoff_argv[] = { "/usr/local/sbin/luckyoff", NULL };
    spawn("/usr/local/sbin/luckyoff", luckyoff_argv);


    mkdir("/run/dbus", 0755);
    mkdir("/run/user", 0755);
    spawn("/usr/bin/dbus-daemon", dbus_argv);
    spawn("/usr/lib/elogind/elogind", elogind_argv);
    spawn("/bin/ip", ip_argv);
    spawn("/sbin/dhcpcd", dhcp_argv);
    spawn("/usr/local/sbin/luckyoff", NULL);
    usleep(500000);

    pid_t openagetty = spawn("/sbin/agetty", agetty_argv);

    return openagetty;
}

void
load_drivers(void)
{
    char *const udevd_argv[] = { "/usr/lib/systemd/systemd-udevd", "--daemon", NULL };
    char *const trig_argv[]  = { "/usr/bin/udevadm", "trigger", "--action=add", NULL };
    char *const settle_argv[] = { "/usr/bin/udevadm", "settle", "--timeout=5", NULL };

    spawn("/usr/lib/systemd/systemd-udevd", udevd_argv);
    waitpid(spawn("/usr/bin/udevadm", trig_argv), NULL, 0);
    waitpid(spawn("/usr/bin/udevadm", settle_argv), NULL, 0);
}



int  
Luckloop(pid_t * agget, sigset_t * SIGNAL)
{
    char *const agetty_argv[] = {
        "/sbin/agetty",
        "--noclear",
        "38400",
        "tty1",
        "linux",
        NULL
    };

    int cmd = 0;
    for (;;)
    {
        int mask;
        sigwait(SIGNAL, &mask);
        if (mask == SIGCHLD)
        {
            pid_t p;
            while ((p = waitpid(-1, NULL, WNOHANG)) > 0 )
            {
                if (p == *agget)
                {
                    sleep(1);
                    *agget = spawn("/sbin/agetty", agetty_argv);
                }
            }
        } else {
            cmd = (mask == SIGTERM || mask == SIGUSR1) ? RB_POWER_OFF
                : (mask == SIGUSR2 || mask == SIGINT)  ? RB_AUTOBOOT : 0;
            break;
        }
    }

    return cmd;
}

void 
LuckyInitOFF(int cmd)
{
    kill(-1, SIGTERM);
    sleep(2);
    kill(-1, SIGKILL);
    while (waitpid(-1, NULL, WNOHANG) > 0);
    sync();
    umount2("/tmp", MNT_DETACH);
    mount(NULL, "/", NULL, MS_REMOUNT | MS_RDONLY, NULL);
    reboot(cmd ? cmd : RB_POWER_OFF);
    for (;;) pause();
}

int 
main(void)
{
    if (getpid() != 1) { fprintf(stderr, "luckyinit: must be PID 1\n"); return 1; }

    sigset_t SIGNAL;

    SETSIG(&SIGNAL);
    mount_allvfs();
    change_hn();
    reboot(RB_DISABLE_CAD);
    load_drivers();
    pid_t agetty = load_programs();
    int cmd = Luckloop(&agetty, &SIGNAL);

    LuckyInitOFF(cmd);
}
