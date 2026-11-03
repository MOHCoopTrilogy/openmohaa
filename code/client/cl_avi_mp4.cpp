/*
===========================================================================
HZM coop - MP4 from the F10 / Film Room renders (demo mode #6, 2026-11-01)

A finished AVI (cl_avi.cpp) is handed to ffmpeg, when ffmpeg is on this PC, and turned into an MP4 beside it.
ffmpeg is never downloaded or shipped: it is found on PATH (or beside the game), or at cl_ffmpegPath.

Why transcode the finished file rather than pipe frames to ffmpeg while rendering: the AVI is always written
first, so a missing, broken or slow ffmpeg can never cost the render. A pipe that fills stalls the game
frame, and a pipe that breaks loses the video. The encode runs as its own low-priority process (2 threads,
the user hears the fans), one at a time, and only while no render is running.

  cl_aviMp4     0 = AVI only, 1 = MP4 and the AVI is removed once the MP4 is written (default),
                2 = MP4 and keep the AVI
  cl_ffmpegPath ""  = search PATH (and the game folder); else the ffmpeg executable or the folder holding it.
                Protected: only the player can set it (it names a program to run). The server filter drops
                unlisted `set`s anyway; this is the second lock. Its file name must be ffmpeg(.exe).
  encodevideo <name> - make an MP4 of videos/<name>.avi now (an AVI kept by mode 2 or 0, or a stopped encode).

H.264 (libx264) first. A build without it (some LGPL builds) is retried once with ffmpeg's own mpeg4 encoder.
On a failure the AVI is always kept and <video>.mp4.log has ffmpeg's error.
===========================================================================
*/

#include "client.h"

#ifdef _WIN32
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#else
#	include <errno.h>
#	include <fcntl.h>
#	include <signal.h>
#	include <sys/resource.h>
#	include <sys/stat.h>
#	include <sys/types.h>
#	include <sys/wait.h>
#	include <unistd.h>
#endif

#include <stdio.h>
#include <string.h>

void FS_HomeRemove(const char *homePath); // files.cpp

static cvar_t *cl_aviMp4;
static cvar_t *cl_ffmpegPath;

#define MP4_QUEUE_MAX 8
#define MP4_ARGS_MAX  96 // [v1.10.59] a montage's inputs + filter graph

typedef struct {
    char aviQ[MAX_QPATH];  // videos/x.avi (game path)
    char mp4Q[MAX_QPATH];  // videos/x.mp4
    char aviOS[MAX_OSPATH];
    char mp4OS[MAX_OSPATH];
    char logOS[MAX_OSPATH];
    qboolean removeAvi; // cl_aviMp4 1, decided when it was queued
    // HZM coop [v1.10.59] other ffmpeg jobs share the queue: MP4K_* (client.h). aviQ / mp4Q are then the
    // input / output, removeAvi removes the input once the output is written. extra: the job's own setting
    int      kind;
    char     extra[256];
    char     musicOS[MAX_OSPATH]; // [v1.10.62] the music bed (a copy out of the pak), "" = none
    qboolean audio;               // the AVI has a game sound track
} mp4Job_t;

static qboolean s_aviAudio; // [v1.10.62] cl_avi.cpp: the AVI just closed had sound (CL_AviMp4_NoteAudio)

void CL_AviMp4_NoteAudio(qboolean audio)
{
    s_aviAudio = audio;
}

static mp4Job_t s_queue[MP4_QUEUE_MAX];
static int      s_queued;

static mp4Job_t s_cur;
static qboolean s_running;
static int      s_attempt; // 0 = libx264, 1 = mpeg4
static int      s_startMs;

#ifdef _WIN32
static HANDLE s_proc;
#else
static pid_t s_pid;
#endif

/*
============
MP4_Basename
============
*/
static const char *MP4_Basename(const char *p)
{
    const char *b = p;
    for (; *p; p++) {
        if (*p == '/' || *p == '\\') {
            b = p + 1;
        }
    }
    return b;
}

/*
============
MP4_FindFFmpeg

The ffmpeg to run, or qfalse. Never runs a program whose file name is not ffmpeg(.exe).
============
*/
static qboolean MP4_FindFFmpeg(char *out, int outSize)
{
    const char *want = cl_ffmpegPath ? cl_ffmpegPath->string : "";

#ifdef _WIN32
    if (want[0]) {
        char  p[MAX_OSPATH];
        DWORD a;

        Q_strncpyz(p, want, sizeof(p));
        a = GetFileAttributesA(p);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            size_t n = strlen(p);
            Q_strcat(p, sizeof(p), (n && (p[n - 1] == '\\' || p[n - 1] == '/')) ? "ffmpeg.exe" : "\\ffmpeg.exe");
            a = GetFileAttributesA(p);
        }
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY) || Q_stricmp(MP4_Basename(p), "ffmpeg.exe")) {
            Com_Printf(S_COLOR_YELLOW "MP4: cl_ffmpegPath \"%s\" is not an ffmpeg.exe\n", want);
            return qfalse;
        }
        Q_strncpyz(out, p, outSize);
        return qtrue;
    }

    // PATH, plus the game's own folder (SearchPath looks beside the exe first)
    {
        DWORD n = SearchPathA(NULL, "ffmpeg.exe", NULL, (DWORD)outSize, out, NULL);
        return (n > 0 && n < (DWORD)outSize) ? qtrue : qfalse;
    }
#else
    if (want[0]) {
        char        p[MAX_OSPATH];
        struct stat st;

        Q_strncpyz(p, want, sizeof(p));
        if (!stat(p, &st) && S_ISDIR(st.st_mode)) {
            size_t n = strlen(p);
            Q_strcat(p, sizeof(p), (n && p[n - 1] == '/') ? "ffmpeg" : "/ffmpeg");
        }
        if (stat(p, &st) || !S_ISREG(st.st_mode) || access(p, X_OK) || strcmp(MP4_Basename(p), "ffmpeg")) {
            Com_Printf(S_COLOR_YELLOW "MP4: cl_ffmpegPath \"%s\" is not an ffmpeg executable\n", want);
            return qfalse;
        }
        Q_strncpyz(out, p, outSize);
        return qtrue;
    }

    {
        const char *path = getenv("PATH");
        char        dir[MAX_OSPATH];

        while (path && *path) {
            const char *sep = strchr(path, ':');
            int         len = sep ? (int)(sep - path) : (int)strlen(path);

            if (len > 0 && len < (int)sizeof(dir) - 8) {
                struct stat st;

                memcpy(dir, path, len);
                dir[len] = 0;
                Com_sprintf(out, outSize, "%s/ffmpeg", dir);
                if (!stat(out, &st) && S_ISREG(st.st_mode) && !access(out, X_OK)) {
                    return qtrue;
                }
            }
            path = sep ? sep + 1 : NULL;
        }
    }
    return qfalse;
#endif
}

/*
============
MP4_BuildArgs
============
*/
static int MP4_MontageArgs(const char **argv, int n, const mp4Job_t *j, int attempt); // [v1.10.59] below

static int MP4_BuildArgs(const char *ffmpeg, const mp4Job_t *j, int attempt, const char **argv)
{
    int n = 0;

    static char vf[384];

    argv[n++] = ffmpeg;
    argv[n++] = "-hide_banner";
    argv[n++] = "-nostdin";
    argv[n++] = "-loglevel";
    argv[n++] = "error";
    argv[n++] = "-y";
    if (j->kind == MP4K_JPG) { // [v1.10.59] a photo's PNG as a high-quality JPG
        argv[n++] = "-i";
        argv[n++] = j->aviOS;
        argv[n++] = "-q:v";
        argv[n++] = "2";
        argv[n++] = j->mp4OS;
        argv[n]   = NULL;
        return n;
    }
    if (j->kind == MP4K_GIF) { // [v1.10.59] extra = "fps width": a two-pass palette in one filter graph
        int fps = 15, w = 480;
        sscanf(j->extra, "%d %d", &fps, &w);
        Com_sprintf(vf, sizeof(vf),
                    "fps=%d,scale=%d:-2:flags=lanczos,split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4",
                    fps, w);
        argv[n++] = "-i";
        argv[n++] = j->aviOS;
        argv[n++] = "-filter_complex";
        argv[n++] = vf;
        argv[n++] = "-loop";
        argv[n++] = "0";
        argv[n++] = j->mp4OS;
        argv[n]   = NULL;
        return n;
    }
    if (j->kind == MP4K_MONTAGE) { // [v1.10.59] extra = the montage's ffmpeg script (filter graph + inputs)
        return MP4_MontageArgs(argv, n, j, attempt);
    }
    argv[n++] = "-i";
    argv[n++] = j->aviOS;
    if (j->kind == MP4K_MP4 && j->musicOS[0]) {
        // HZM coop [v1.10.62] the music bed: looped under the picture's length, ducked (a sidechain compressor keyed
        // on the game sound) when the game gets loud, then mixed under it
        static char fc[512];
        float       vol = Cvar_VariableValue("demo_musicVolume");
        if (vol <= 0.0f || vol > 1.0f) {
            vol = 0.35f;
        }
        argv[n++] = "-stream_loop";
        argv[n++] = "-1";
        argv[n++] = "-i";
        argv[n++] = j->musicOS;
        if (j->audio) {
            Com_sprintf(fc, sizeof(fc),
                "[1:a]volume=%.2f,aresample=48000,aformat=channel_layouts=stereo[m];[0:a]aformat=channel_layouts=stereo,asplit=2[g][k];"
                "[m][k]sidechaincompress=threshold=0.08:ratio=8:attack=20:release=600[d];[g][d]amix=inputs=2:duration=first:normalize=0,alimiter=limit=0.89[a]",
                vol);
        } else {
            Com_sprintf(fc, sizeof(fc), "[1:a]volume=%.2f,aresample=48000[a]", vol);
        }
        argv[n++] = "-filter_complex";
        argv[n++] = fc;
        argv[n++] = "-map";
        argv[n++] = "0:v";
        argv[n++] = "-map";
        argv[n++] = "[a]";
        argv[n++] = "-shortest";
    }
    argv[n++] = "-c:a"; // HZM coop [render sound] the AVI's PCM track as AAC (no track = nothing to map)
    argv[n++] = "aac";
    argv[n++] = "-b:a";
    argv[n++] = "192k";
    argv[n++] = "-vf";
    argv[n++] = j->extra[0] ? j->extra : "scale=trunc(iw/2)*2:trunc(ih/2)*2"; // 4:2:0 needs even sizes; [v1.10.59] or the render preset's
    if (attempt == 0) {
        argv[n++] = "-c:v";
        argv[n++] = "libx264";
        argv[n++] = "-preset";
        argv[n++] = "veryfast";
        argv[n++] = "-crf";
        argv[n++] = "20";
    } else {
        argv[n++] = "-c:v";
        argv[n++] = "mpeg4";
        argv[n++] = "-q:v";
        argv[n++] = "3";
    }
    argv[n++] = "-pix_fmt";
    argv[n++] = "yuv420p";
    argv[n++] = "-movflags";
    argv[n++] = "+faststart";
    argv[n++] = "-threads";
    argv[n++] = "2";
    argv[n++] = j->mp4OS;
    argv[n]   = NULL;
    return n;
}

#ifdef _WIN32
/*
============
MP4_AppendQuoted - CommandLineToArgvW rules: backslashes before a quote are doubled.
============
*/
static void MP4_AppendQuoted(char *cmd, size_t size, const char *arg)
{
    size_t len = strlen(cmd);
    int    bs  = 0;

    if (len && len + 1 < size) {
        cmd[len++] = ' ';
    }
    if (len + 1 < size) {
        cmd[len++] = '"';
    }
    for (; *arg && len + 4 < size; arg++) {
        if (*arg == '\\') {
            bs++;
            cmd[len++] = '\\';
            continue;
        }
        if (*arg == '"') {
            while (bs-- > 0 && len + 4 < size) {
                cmd[len++] = '\\';
            }
            cmd[len++] = '\\';
        }
        bs         = 0;
        cmd[len++] = *arg;
    }
    while (bs-- > 0 && len + 3 < size) {
        cmd[len++] = '\\';
    }
    if (len + 1 < size) {
        cmd[len++] = '"';
    }
    cmd[len] = 0;
}
#endif

/*
============
MP4_Spawn

Starts ffmpeg below normal priority with its stderr in the job's .log. It inherits that one handle and nothing
else: an inherited game socket would keep the port bound while an encode outlives a quit.
============
*/
static qboolean MP4_Spawn(const char *ffmpeg, const mp4Job_t *j, int attempt)
{
    const char *argv[MP4_ARGS_MAX];

    MP4_BuildArgs(ffmpeg, j, attempt, argv);

#ifdef _WIN32
    {
        static char                  cmd[8192];
        SECURITY_ATTRIBUTES          sa;
        HANDLE                       hLog;
        STARTUPINFOEXA               si;
        PROCESS_INFORMATION          pi;
        SIZE_T                       attrSize = 0;
        LPPROC_THREAD_ATTRIBUTE_LIST attrs    = NULL;
        BOOL                         ok;
        int                          i;

        cmd[0] = 0;
        for (i = 0; argv[i]; i++) {
            MP4_AppendQuoted(cmd, sizeof(cmd), argv[i]);
        }

        memset(&sa, 0, sizeof(sa));
        sa.nLength        = sizeof(sa);
        sa.bInheritHandle = TRUE;
        hLog              = CreateFileA(
            j->logOS, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL
        );
        if (hLog == INVALID_HANDLE_VALUE) {
            Com_Printf(S_COLOR_YELLOW "MP4: could not create %s\n", j->logOS);
            return qfalse;
        }

        InitializeProcThreadAttributeList(NULL, 1, 0, &attrSize);
        attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, attrSize);
        if (!attrs || !InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize)
            || !UpdateProcThreadAttribute(
                attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &hLog, sizeof(HANDLE), NULL, NULL
            )) {
            if (attrs) {
                HeapFree(GetProcessHeap(), 0, attrs);
            }
            CloseHandle(hLog);
            Com_Printf(S_COLOR_YELLOW "MP4: could not set up the ffmpeg process\n");
            return qfalse;
        }

        memset(&si, 0, sizeof(si));
        si.StartupInfo.cb         = sizeof(si);
        si.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput  = NULL;
        si.StartupInfo.hStdOutput = hLog;
        si.StartupInfo.hStdError  = hLog;
        si.lpAttributeList        = attrs;
        memset(&pi, 0, sizeof(pi));

        // Out of the game's job object when that is allowed, so an encode still running at quit can finish
        // (a launcher's kill-on-close job would end it with the game). A job without BREAKAWAY_OK refuses
        // that flag (access denied): then start it inside the job, as before - the AVI is kept either way.
        ok = CreateProcessA(
            ffmpeg,
            cmd,
            NULL,
            NULL,
            TRUE,
            CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT | CREATE_BREAKAWAY_FROM_JOB,
            NULL,
            NULL,
            &si.StartupInfo,
            &pi
        );
        if (!ok && GetLastError() == ERROR_ACCESS_DENIED) {
            ok = CreateProcessA(
                ffmpeg,
                cmd,
                NULL,
                NULL,
                TRUE,
                CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT,
                NULL,
                NULL,
                &si.StartupInfo,
                &pi
            );
        }

        DeleteProcThreadAttributeList(attrs);
        HeapFree(GetProcessHeap(), 0, attrs);
        CloseHandle(hLog);

        if (!ok) {
            Com_Printf(S_COLOR_YELLOW "MP4: could not start %s (error %lu)\n", ffmpeg, GetLastError());
            return qfalse;
        }
        CloseHandle(pi.hThread);
        s_proc = pi.hProcess;
        return qtrue;
    }
#else
    {
        int   logFd = open(j->logOS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        pid_t pid;

        if (logFd < 0) {
            Com_Printf(S_COLOR_YELLOW "MP4: could not create %s\n", j->logOS);
            return qfalse;
        }

        pid = fork();
        if (pid == 0) {
            // child: only async-signal-safe calls until exec
            int fd, nullFd = open("/dev/null", O_RDONLY);
            if (nullFd >= 0) {
                dup2(nullFd, 0);
            }
            dup2(logFd, 1);
            dup2(logFd, 2);
            for (fd = 3; fd < 1024; fd++) {
                close(fd); // no game socket or file outlives the game in ffmpeg
            }
            setpriority(PRIO_PROCESS, 0, 10);
            execv(argv[0], (char *const *)argv);
            _exit(127);
        }
        close(logFd);
        if (pid < 0) {
            Com_Printf(S_COLOR_YELLOW "MP4: could not start %s\n", ffmpeg);
            return qfalse;
        }
        s_pid = pid;
        return qtrue;
    }
#endif
}

/*
============
MP4_Poll - qtrue when the running encode has finished; *code is its exit code.
============
*/
static qboolean MP4_Poll(int *code)
{
#ifdef _WIN32
    DWORD ec = 1;

    if (WaitForSingleObject(s_proc, 0) != WAIT_OBJECT_0) {
        return qfalse;
    }
    GetExitCodeProcess(s_proc, &ec);
    CloseHandle(s_proc);
    s_proc = NULL;
    *code  = (int)ec;
    return qtrue;
#else
    int   status = 0;
    pid_t r      = waitpid(s_pid, &status, WNOHANG);

    if (r == 0) {
        return qfalse;
    }
    *code = (r == s_pid && WIFEXITED(status)) ? WEXITSTATUS(status) : 1;
    s_pid = 0;
    return qtrue;
#endif
}

static long MP4_FileSize(const char *os)
{
    FILE *f = fopen(os, "rb");
    long  n;

    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fclose(f);
    return n;
}

/*
============
MP4_PrintLogTail - ffmpeg's last line, so the console says why.
============
*/
static void MP4_PrintLogTail(const char *os)
{
    char  buf[1024];
    FILE *f = fopen(os, "rb");
    long  size;
    int   n;
    char *line, *p;

    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, size > (long)sizeof(buf) - 1 ? size - (long)sizeof(buf) + 1 : 0, SEEK_SET);
    n = (int)fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n > 0 ? n : 0] = 0;

    for (p = buf + strlen(buf); p > buf && (p[-1] == '\n' || p[-1] == '\r' || p[-1] == ' '); p--) {
        p[-1] = 0;
    }
    line = buf;
    for (p = buf; *p; p++) {
        if (*p == '\n' || *p == '\r') {
            line = p + 1;
        }
    }
    if (*line) {
        Com_Printf(S_COLOR_YELLOW "MP4: ffmpeg says: %s\n", line);
    }
}

/*
============
MP4_StartNext
============
*/
static void MP4_StartNext(void)
{
    char ffmpeg[MAX_OSPATH];

    while (s_queued > 0 && !s_running) {
        s_cur = s_queue[0];
        memmove(&s_queue[0], &s_queue[1], (s_queued - 1) * sizeof(mp4Job_t));
        s_queued--;

        if (!MP4_FindFFmpeg(ffmpeg, sizeof(ffmpeg))) {
            Com_Printf(
                "MP4: ffmpeg not found (put it on PATH or set cl_ffmpegPath) - %s stays as the video\n", s_cur.aviQ
            );
            continue;
        }
        s_attempt = 0;
        if (MP4_Spawn(ffmpeg, &s_cur, s_attempt)) {
            s_running = qtrue;
            s_startMs = Sys_Milliseconds();
            Com_Printf("MP4: encoding %s with ffmpeg (low priority)...\n", s_cur.mp4Q);
        }
    }
}

/*
============
MP4_Queue
============
*/
static void MP4_Queue(const char *aviQ, qboolean removeAvi)
{
    mp4Job_t   *j;
    const char *home = Cvar_VariableString("fs_homepath");
    const char *game = FS_GetCurrentGameDir();
    size_t      n;

    if (s_queued >= MP4_QUEUE_MAX) {
        Com_Printf(S_COLOR_YELLOW "MP4: too many encodes waiting - %s stays as the video\n", aviQ);
        return;
    }

    j = &s_queue[s_queued];
    memset(j, 0, sizeof(*j));
    Q_strncpyz(j->aviQ, aviQ, sizeof(j->aviQ));
    Q_strncpyz(j->mp4Q, aviQ, sizeof(j->mp4Q));
    n = strlen(j->mp4Q);
    if (n > 4 && !Q_stricmp(j->mp4Q + n - 4, ".avi")) {
        j->mp4Q[n - 4] = 0; // videos/x.avi -> videos/x.mp4 (a 2 GB split, x.avi_, gives x.avi_.mp4)
    }
    Q_strcat(j->mp4Q, sizeof(j->mp4Q), ".mp4");

    Q_strncpyz(j->aviOS, FS_BuildOSPath(home, game, j->aviQ), sizeof(j->aviOS));
    Q_strncpyz(j->mp4OS, FS_BuildOSPath(home, game, j->mp4Q), sizeof(j->mp4OS));
    Com_sprintf(j->logOS, sizeof(j->logOS), "%s.log", j->mp4OS);
    j->removeAvi = removeAvi;
    Q_strncpyz(j->extra, CL_DemoRender_Vf(), sizeof(j->extra)); // [v1.10.59] the render preset's size / crop
    j->kind  = MP4K_MP4;
    j->audio = s_aviAudio;
    {
        // HZM coop [v1.10.62] the music bed: a demo render (not a montage clip), copied out of the pak for ffmpeg
        const char *mus = Cvar_VariableString("demo_musicBed");
        if (mus[0] && clc.demoplaying && !CL_DemoMontage_Busy()) {
            void *data = NULL;
            int   len  = FS_ReadFile(mus, &data);
            if (len > 0 && data) {
                char q[MAX_QPATH];
                Com_sprintf(q, sizeof(q), "%s.music.mp3", j->mp4Q);
                FS_WriteFile(q, data, len);
                FS_FreeFile(data);
                Q_strncpyz(j->musicOS, FS_BuildOSPath(home, game, q), sizeof(j->musicOS));
                Com_Printf("^~^~^ DEMOMUSIC bed %s under %s (game sound %d)\n", mus, j->mp4Q, j->audio);
            } else {
                Com_Printf(S_COLOR_YELLOW "MP4: could not read the music bed %s\n", mus);
            }
        }
    }
    s_queued++;

    if (!CL_VideoRecording()) {
        MP4_StartNext();
    }
}

/*
============
CL_AviMp4_QueueJob - HZM coop [v1.10.59] a photo's JPG, a GIF, a montage: in -> out (game paths)
============
*/
void CL_AviMp4_QueueJobEx(int kind, const char *inQ, const char *outQ, qboolean removeIn, const char *extra)
{
    mp4Job_t   *j;
    const char *home = Cvar_VariableString("fs_homepath");
    const char *game = FS_GetCurrentGameDir();
    char        probe[MAX_OSPATH];

    if (!MP4_FindFFmpeg(probe, sizeof(probe))) {
        Com_Printf("ffmpeg not found (put it on PATH or set cl_ffmpegPath) - %s not made\n", outQ);
        CL_DemoEd_Toast(va("No ffmpeg on this PC: %s not made", outQ));
        return;
    }
    if (s_queued >= MP4_QUEUE_MAX) {
        Com_Printf(S_COLOR_YELLOW "ffmpeg: too many jobs waiting - %s not made\n", outQ);
        return;
    }
    j = &s_queue[s_queued];
    memset(j, 0, sizeof(*j));
    j->kind = kind;
    Q_strncpyz(j->aviQ, inQ, sizeof(j->aviQ));
    Q_strncpyz(j->mp4Q, outQ, sizeof(j->mp4Q));
    Q_strncpyz(j->aviOS, FS_BuildOSPath(home, game, j->aviQ), sizeof(j->aviOS));
    Q_strncpyz(j->mp4OS, FS_BuildOSPath(home, game, j->mp4Q), sizeof(j->mp4OS));
    Com_sprintf(j->logOS, sizeof(j->logOS), "%s.log", j->mp4OS);
    Q_strncpyz(j->extra, extra ? extra : "", sizeof(j->extra));
    j->removeAvi = removeIn;
    s_queued++;
    Com_Printf("ffmpeg: %s queued\n", outQ);
    if (!CL_VideoRecording()) {
        MP4_StartNext();
    }
}

void CL_AviMp4_QueueJob(int kind, const char *inQ, const char *outQ, qboolean removeIn)
{
    CL_AviMp4_QueueJobEx(kind, inQ, outQ, removeIn, NULL);
}

/*
============
CL_AviMp4_Queue - cl_avi.cpp, once an AVI is closed (aviQ is the game path it was written to).
============
*/
void CL_AviMp4_Queue(const char *aviQ)
{
    char extra[64];
    if (CL_DemoRender_Gif(extra, sizeof(extra))) { // [v1.10.59] the GIF preset: a GIF instead of an MP4
        char   gq[MAX_QPATH];
        size_t n;
        Q_strncpyz(gq, aviQ, sizeof(gq));
        n = strlen(gq);
        if (n > 4 && !Q_stricmp(gq + n - 4, ".avi")) {
            gq[n - 4] = 0;
        }
        Q_strcat(gq, sizeof(gq), ".gif");
        CL_AviMp4_QueueJobEx(MP4K_GIF, aviQ, gq, (cl_aviMp4 && cl_aviMp4->integer == 1) ? qtrue : qfalse, extra);
        return;
    }
    if (!cl_aviMp4 || !cl_aviMp4->integer) {
        return;
    }
    MP4_Queue(aviQ, cl_aviMp4->integer == 1 ? qtrue : qfalse);
}

/*
============
MP4_MontageArgs - HZM coop [v1.10.59] a montage: extra is the OS path of a text file of ffmpeg arguments,
one per line (inputs, the filter graph, the maps), written by cl_demomontage.cpp; then the output part.
============
*/
static int MP4_MontageArgs(const char **argv, int n, const mp4Job_t *j, int attempt)
{
    static char  buf[16384];
    static char *lines[MP4_ARGS_MAX];
    FILE        *f = fopen(j->extra, "rb");
    int          len, k = 0, i;
    char        *p;

    buf[0] = 0;
    if (f) {
        len = (int)fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[len > 0 ? len : 0] = 0;
    }
    for (p = buf; *p && k < MP4_ARGS_MAX - 26;) {
        char *e = strchr(p, '\n');
        if (e) {
            *e = 0;
            if (e > p && e[-1] == '\r') {
                e[-1] = 0;
            }
        }
        if (*p) {
            lines[k++] = p;
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
    for (i = 0; i < k; i++) {
        argv[n++] = lines[i];
    }
    if (attempt == 0) {
        argv[n++] = "-c:v";
        argv[n++] = "libx264";
        argv[n++] = "-preset";
        argv[n++] = "veryfast";
        argv[n++] = "-crf";
        argv[n++] = "20";
    } else {
        argv[n++] = "-c:v";
        argv[n++] = "mpeg4";
        argv[n++] = "-q:v";
        argv[n++] = "3";
    }
    argv[n++] = "-pix_fmt";
    argv[n++] = "yuv420p";
    argv[n++] = "-c:a";
    argv[n++] = "aac";
    argv[n++] = "-b:a";
    argv[n++] = "192k";
    argv[n++] = "-movflags";
    argv[n++] = "+faststart";
    argv[n++] = "-threads";
    argv[n++] = "2";
    argv[n++] = j->mp4OS;
    argv[n]   = NULL;
    return n;
}

/*
============
CL_AviMp4_Frame - from CL_Frame: finish an encode, start the next once no render is running.
============
*/
void CL_AviMp4_Frame(void)
{
    int code;

    if (s_running && MP4_Poll(&code)) {
        long size = MP4_FileSize(s_cur.mp4OS);

        s_running = qfalse;
        if (s_cur.musicOS[0] && (code == 0 || s_attempt > 0)) {
            remove(s_cur.musicOS); // [v1.10.62] the music bed's copy (kept for the MPEG-4 retry)
        }
        if (code == 0 && size > 0) {
            remove(s_cur.logOS);
            Com_Printf(
                "MP4: wrote %s (%.1f MB, %.0f s)\n",
                s_cur.mp4Q,
                size / (1024.0 * 1024.0),
                (Sys_Milliseconds() - s_startMs) / 1000.0
            );
            if (s_cur.removeAvi) {
                remove(s_cur.aviOS);
            }
            Com_Printf("^~^~^ FFJOB done %d %s\n", s_cur.kind, s_cur.mp4Q);
            if (s_cur.kind == MP4K_MONTAGE) {
                CL_DemoMontage_EncodeDone(qtrue);
            }
            if (s_cur.kind != MP4K_MP4) {
                CL_DemoEd_Toast(va("SAVED   %s", s_cur.mp4Q));
            }
        } else if (s_attempt == 0 && (s_cur.kind == MP4K_MP4 || s_cur.kind == MP4K_MONTAGE)) {
            char ffmpeg[MAX_OSPATH];

            // most likely a build without libx264: once more with ffmpeg's own MPEG-4 encoder
            MP4_PrintLogTail(s_cur.logOS);
            remove(s_cur.mp4OS);
            s_attempt = 1;
            if (MP4_FindFFmpeg(ffmpeg, sizeof(ffmpeg)) && MP4_Spawn(ffmpeg, &s_cur, s_attempt)) {
                s_running = qtrue;
                Com_Printf("MP4: no H.264 - trying MPEG-4 for %s...\n", s_cur.mp4Q);
            }
        } else {
            MP4_PrintLogTail(s_cur.logOS);
            remove(s_cur.mp4OS);
            Com_Printf(S_COLOR_YELLOW "MP4: ffmpeg failed (%d) - %s is kept, see %s.log\n", code, s_cur.aviQ, s_cur.mp4Q);
            Com_Printf("^~^~^ FFJOB failed %d %s\n", s_cur.kind, s_cur.mp4Q);
            if (s_cur.kind == MP4K_MONTAGE) {
                CL_DemoMontage_EncodeDone(qfalse);
            }
        }
    }

    if (!s_running && s_queued > 0 && !CL_VideoRecording()) {
        MP4_StartNext();
    }
}

/*
============
CL_AviMp4_Shutdown - on quit. A running encode is left to finish on its own (the AVI is kept, it cannot be
removed after us); a waiting one is started so a render that ended with the quit still gets its MP4.
============
*/
void CL_AviMp4_Shutdown(void)
{
    if (!s_running && s_queued > 0) {
        MP4_StartNext();
    }
    if (s_running) {
        Com_Printf("MP4: %s finishes in the background; %s is kept\n", s_cur.mp4Q, s_cur.aviQ);
#ifdef _WIN32
        CloseHandle(s_proc);
        s_proc = NULL;
#endif
        s_running = qfalse;
    }
    s_queued = 0;
}

/*
============
CL_EncodeVideo_f - encodevideo <name>: videos/<name>.avi to MP4.
============
*/
static void CL_EncodeVideo_f(void)
{
    char name[MAX_QPATH];

    if (Cmd_Argc() != 2) {
        Com_Printf("usage: encodevideo <name>   (videos/<name>.avi to videos/<name>.mp4 with ffmpeg)\n");
        return;
    }
    if (strstr(Cmd_Argv(1), "..") || strchr(Cmd_Argv(1), ':')) {
        Com_Printf("encodevideo: bad name\n");
        return;
    }
    Com_sprintf(name, sizeof(name), "videos/%s", Cmd_Argv(1));
    COM_DefaultExtension(name, sizeof(name), ".avi");
    if (!FS_FileExists(name)) {
        Com_Printf("encodevideo: %s not found\n", name);
        return;
    }

    // asked for by name: encode even when cl_aviMp4 is 0, and never remove that AVI
    MP4_Queue(name, qfalse);
}

/*
============
CL_AviMp4_Init - from CL_Init
============
*/
void CL_AviMp4_Init(void)
{
    cl_aviMp4     = Cvar_Get("cl_aviMp4", "1", CVAR_ARCHIVE);
    cl_ffmpegPath = Cvar_Get("cl_ffmpegPath", "", CVAR_ARCHIVE | CVAR_PROTECTED);
    Cmd_AddCommand("encodevideo", CL_EncodeVideo_f);
}
