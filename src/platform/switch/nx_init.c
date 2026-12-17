/* Nintendo Switch start-up and shutdown, through libnx's userAppInit and
 * userAppExit hooks (called before main and after it returns), so main.c
 * and the rest of the platform layer stay the same as on the PC.
 *
 * - Logs: stdout and stderr go to nxlink when the NRO was sent with
 *   `nxlink -s`, otherwise to sdmc:/switch/gdl/gdl.log (the run before's
 *   is previous-run.log).
 * - Settings: the PC reads GDL_* environment variables; Horizon has none,
 *   so they come from sdmc:/switch/gdl/env.txt (KEY=VALUE lines, # for
 *   comments), then the defaults below fill in what is left.
 * - Files: the player's game files are under sdmc:/switch/gdl/ (an
 *   extracted disc in disc/, or a disc image gdl.iso); saves and the other
 *   Xbox drives go in user/. The NRO's romfs holds port files only, never
 *   game files. Layout: docs/switch.md.
 * - exit-state.txt: removed at start and written as "clean" at a normal
 *   exit, so a hardware run can tell a crash from a quit
 *   (docs/switch.md, section 3).
 */
#include <switch.h>

#include "nx_platform.h"

#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>


/* The NRO's folder on the SD card. */
const char gdl_nx_dir[] = "sdmc:/switch/gdl";

/* gdl_nx_dir plus leaf, in one of a few buffers so a call can use two. */
/* The process's memory in use and its limit (the heap included). */
void gdl_nx_memory(uint64_t *used, uint64_t *total)
{
    svcGetInfo(used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
}

const char *gdl_nx_path(const char *leaf)
{
    static char buf[4][256];
    static int k;
    char *b = buf[k++ & 3];
    snprintf(b, sizeof buf[0], "%s%s", gdl_nx_dir, leaf);
    return b;
}

static int nxlink_sock = -1;
static int have_sockets, have_romfs;

static int is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void open_log(void)
{
    /* __nxlink_host is set when nxlink started this NRO. */
    if (__nxlink_host.s_addr != 0 && socketInitializeDefault() == 0) {
        have_sockets = 1;
        nxlink_sock = nxlinkStdio();
        if (nxlink_sock >= 0)
            return;
    }
    /* The last run's log stays as previous-run.log, so a problem report
     * after a crash still has it (docs/report.md). */
    remove(gdl_nx_path("/previous-run.log"));
    rename(gdl_nx_path("/gdl.log"), gdl_nx_path("/previous-run.log"));
    if (freopen(gdl_nx_path("/gdl.log"), "w", stdout))
        dup2(fileno(stdout), fileno(stderr));
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
}

/* LAN play's sockets (src/platform/xdk/xapi/net.c): already up when
 * nxlink started the NRO. 0 once they are. */
int gdl_nx_sockets(void)
{
    if (!have_sockets && socketInitializeDefault() == 0)
        have_sockets = 1;
    return have_sockets ? 0 : -1;
}

/* Online play's resume token (src/platform/xdk/xapi/net.c): bytes from
 * libnx's random source, a CSPRNG the kernel's entropy seeds. */
int gdl_nx_random(void *out, size_t n)
{
    randomGet(out, n);
    return 1;
}

/* The sockets down now, not at exit, unless nxlink's log still needs
 * them: before an update hands over to the next NRO, whose loader runs in
 * this same process (src/game/net_screen.c). */
void gdl_nx_sockets_exit(void)
{
    if (have_sockets && nxlink_sock < 0) {
        socketExit();
        have_sockets = 0;
    }
}

/* Sleep drops the console's Wi-Fi, and with it nxlink's log socket: the
 * rest of a run logged there would be lost. After a wake the log goes on
 * in gdl.log on the SD card, appended, with a line saying so in both. */
void gdl_nx_log_after_wake(void)
{
    if (nxlink_sock < 0)
        return;
    printf("gdl: woke from sleep: the log goes on in %s\n", gdl_nx_path("/gdl.log"));
    fflush(stdout);
    fflush(stderr);
    if (freopen(gdl_nx_path("/gdl.log"), "a", stdout))
        dup2(fileno(stdout), fileno(stderr));
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    close(nxlink_sock);
    nxlink_sock = -1;
    printf("gdl: log continued here after a wake from sleep (it was on nxlink)\n");
}

static char *trim(char *s)
{
    char *e;

    while (*s == ' ' || *s == '\t')
        s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
        *--e = 0;
    return s;
}

/* env.txt wins over the defaults; a variable already set wins over both. */
static void load_env_file(void)
{
    char line[512];
    FILE *f = fopen(gdl_nx_path("/env.txt"), "r");

    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        char *s = trim(line), *eq;
        if (!*s || *s == '#' || !(eq = strchr(s, '=')))
            continue;
        *eq = 0;
        setenv(trim(s), trim(eq + 1), 0);
    }
    fclose(f);
}

static void set_defaults(void)
{
    /* Face buttons map by position (docs/switch.md, "Pads"): Nintendo B
     * (bottom) is the Xbox A, A (right) is B, Y (left) is X, X (top) is Y.
     * switch-sdl2's built-in mapping is already positional; SDL reads hints
     * from the environment, and this keeps a label swap from ever applying. */
    setenv("SDL_GAMECONTROLLER_USE_BUTTON_LABELS", "0", 0);
    setenv("GDL_USER_DIR", gdl_nx_path("/user"), 0);
    if (is_dir(gdl_nx_path("/disc")))
        setenv("GDL_DISC_DIR", gdl_nx_path("/disc"), 0);
    else if (is_file(gdl_nx_path("/gdl.iso")))
        setenv("GDL_DISC_IMAGE", gdl_nx_path("/gdl.iso"), 0);
    /* The game's progress watchdog (src/game/watchdog.c): 20 s without a
     * new frame stops the run with a report. env.txt can change it; 0 is
     * off. Only the gdl NRO has the watchdog; others ignore this. */
    setenv("GDL_WATCHDOG", "20", 0);
}

void userAppInit(void)
{
    mkdir(gdl_nx_dir, 0777);
    /* The settings file goes in user/ before the saves have made it. */
    mkdir(gdl_nx_path("/user"), 0777);
    remove(gdl_nx_path("/exit-state.txt"));
    open_log();
    gdl_nx_heap_log_start();
    /* Empty today; for the port's own files later (shaders, fonts, a
     * launcher UI). Never game files. */
    have_romfs = R_SUCCEEDED(romfsInit());
    load_env_file();
    set_defaults();
    printf("gdl: Switch start, applet type %d, log to %s\n", (int)appletGetAppletType(),
           nxlink_sock >= 0 ? "nxlink" : gdl_nx_path("/gdl.log"));
    if (appletGetAppletType() != AppletType_Application &&
        appletGetAppletType() != AppletType_SystemApplication)
        printf("gdl: applet mode (small heap); start from a game with R held for full memory\n");
}

void userAppExit(void)
{
    FILE *f = fopen(gdl_nx_path("/exit-state.txt"), "w");

    if (f) {
        fputs("clean\n", f);
        fclose(f);
    }
    fflush(stdout);
    fflush(stderr);
    if (have_romfs)
        romfsExit();
    if (nxlink_sock >= 0)
        close(nxlink_sock);
    if (have_sockets)
        socketExit();
    /* Last: what this run leaves locked for the next NRO (nx_heap.c). */
    gdl_nx_heap_check_exit(nxlink_sock < 0);
}
