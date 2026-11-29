/* Switch tarafi: ekran (EGL), giris, zaman, ses, dosya. */
#include <switch.h>
#include <EGL/egl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "psp_compat.h"

/* ---------------- ekran ---------------- */
static EGLDisplay dpy = EGL_NO_DISPLAY;
static EGLSurface srf = EGL_NO_SURFACE;
static EGLContext ctx = EGL_NO_CONTEXT;

static void fatal_screen(const char *what) {
    consoleInit(NULL);
    printf("MinerCraft baslatilamadi: %s (EGL 0x%x)\n+ tusu: cikis\n", what, (unsigned)eglGetError());
    PadState p;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&p);
    while (appletMainLoop()) {
        padUpdate(&p);
        if (padGetButtonsDown(&p) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    exit(1);
}

void plat_video_init(void) {
    NWindow *win = nwindowGetDefault();
    nwindowSetDimensions(win, PLAT_W, PLAT_H);
    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL)) fatal_screen("eglInitialize");
    eglBindAPI(EGL_OPENGL_ES_API);
    static const EGLint cfg_attr[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24, EGL_NONE
    };
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n) || n < 1) fatal_screen("eglChooseConfig");
    srf = eglCreateWindowSurface(dpy, cfg, win, NULL);
    if (srf == EGL_NO_SURFACE) fatal_screen("eglCreateWindowSurface");
    static const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, srf, srf, ctx)) fatal_screen("eglCreateContext");
    eglSwapInterval(dpy, 1);
}
void plat_swap(void) { eglSwapBuffers(dpy, srf); }

static void video_exit(void) {
    if (dpy == EGL_NO_DISPLAY) return;
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
    if (srf != EGL_NO_SURFACE) eglDestroySurface(dpy, srf);
    eglTerminate(dpy);
    dpy = EGL_NO_DISPLAY;
}

/* ---------------- giris ---------------- */
static PadState g_pad;
void plat_input_init(void) {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
}
static u8 axis(int v) {
    int a = 128 + v * 127 / 32767;
    return (u8)(a < 0 ? 0 : (a > 255 ? 255 : a));
}
int sceCtrlPeekBufferPositive(SceCtrlData *d, int n) {
    (void)n;
    if (!appletMainLoop()) sceKernelExitGame();
    padUpdate(&g_pad);
    u64 b = padGetButtons(&g_pad);
    static const struct { u64 nx; u32 sw; } MAP[] = {
        {HidNpadButton_A, SW_A}, {HidNpadButton_B, SW_B}, {HidNpadButton_X, SW_X}, {HidNpadButton_Y, SW_Y},
        {HidNpadButton_StickL, SW_LSTICK}, {HidNpadButton_StickR, SW_RSTICK},
        {HidNpadButton_L, SW_L}, {HidNpadButton_R, SW_R}, {HidNpadButton_ZL, SW_ZL}, {HidNpadButton_ZR, SW_ZR},
        {HidNpadButton_Plus, SW_PLUS}, {HidNpadButton_Minus, SW_MINUS},
        {HidNpadButton_Left, SW_LEFT}, {HidNpadButton_Up, SW_UP}, {HidNpadButton_Right, SW_RIGHT}, {HidNpadButton_Down, SW_DOWN},
    };
    d->Buttons = 0;
    for (unsigned i = 0; i < sizeof(MAP) / sizeof(MAP[0]); i++)
        if (b & MAP[i].nx) d->Buttons |= MAP[i].sw;
    HidAnalogStickState l = padGetStickPos(&g_pad, 0), r = padGetStickPos(&g_pad, 1);
    d->Lx = axis(l.x); d->Ly = axis(-l.y); /* oyun: yukari = kucuk deger */
    d->Rx = axis(r.x); d->Ry = axis(-r.y);
    return 1;
}

/* ---------------- zaman ve dosya ---------------- */
u64 sceKernelGetSystemTimeWide(void) { return armTicksToNs(armGetSystemTick()) / 1000; }
int sceIoMkdir(const char *path, int mode) { return mkdir(path, mode); }

/* ---------------- ses: oyun 22050 Hz uretir, Switch 48000 Hz calar ---------------- */
#define NBUF 3
#define BUFBYTES 0x2000
static volatile int quitting;
static Thread snd_thread;
static int snd_made, audio_on, in_samples, queued;
static AudioOutBuffer abufs[NBUF];
static int (*snd_entry)(SceSize, void *);

static void thread_tramp(void *arg) { (void)arg; snd_entry(0, NULL); }
int sceKernelCreateThread(const char *name, int (*entry)(SceSize, void *), int prio, int stack, int attr, void *opt) {
    (void)name; (void)prio; (void)stack; (void)attr; (void)opt;
    snd_entry = entry;
    if (R_FAILED(threadCreate(&snd_thread, thread_tramp, NULL, NULL, 0x20000, 0x2B, -2))) return -1;
    snd_made = 1;
    return 1;
}
int sceKernelStartThread(int id, SceSize args, void *argp) {
    (void)id; (void)args; (void)argp;
    return R_FAILED(threadStart(&snd_thread)) ? -1 : 0;
}

int sceAudioChReserve(int channel, int samples, int format) {
    (void)channel; (void)format;
    if (R_FAILED(audoutInitialize())) return -1;
    for (int i = 0; i < NBUF; i++) {
        abufs[i].buffer = memalign(0x1000, BUFBYTES);
        if (!abufs[i].buffer) return -1;
        abufs[i].buffer_size = BUFBYTES;
    }
    if (R_FAILED(audoutStartAudioOut())) return -1;
    audio_on = 1;
    in_samples = samples;
    return 0;
}
int sceAudioOutputPannedBlocking(int channel, int voll, int volr, void *buf) {
    (void)channel; (void)voll; (void)volr;
    AudioOutBuffer *b = NULL;
    if (quitting) return -1;
    if (queued < NBUF) b = &abufs[queued++];
    while (!b) {
        u32 count = 0;
        AudioOutBuffer *done = NULL;
        if (R_SUCCEEDED(audoutGetReleasedAudioOutBuffer(&done, &count)) && count && done) { b = done; break; }
        audoutWaitPlayFinish(&done, &count, 50000000ULL);
        if (count && done) b = done;
        if (quitting) return -1;
    }
    /* dogrusal yeniden ornekleme; 'pos' parcalar arasinda surer, 'prev' onceki parcanin son ornegi */
    static u32 pos;
    static s16 prev[2];
    const s16 *in = buf;
    s16 *out = b->buffer;
    const u32 step = (u32)(((u64)22050 << 16) / 48000), end = (u32)in_samples << 16;
    int n = 0;
    while (pos < end && n < BUFBYTES / 4) {
        int i = pos >> 16, f = (pos & 0xFFFF) >> 1;
        for (int c = 0; c < 2; c++) {
            int a = i ? in[(i - 1) * 2 + c] : prev[c], z = in[i * 2 + c];
            out[n * 2 + c] = (s16)(a + (((z - a) * f) >> 15));
        }
        n++;
        pos += step;
    }
    pos -= end;
    prev[0] = in[(in_samples - 1) * 2]; prev[1] = in[(in_samples - 1) * 2 + 1];
    b->data_size = (u64)n * 4;
    b->data_offset = 0;
    audoutAppendAudioOutBuffer(b);
    return 0;
}

void sceKernelExitGame(void) {
    quitting = 1;
    if (snd_made) { threadWaitForExit(&snd_thread); threadClose(&snd_thread); }
    if (audio_on) { audoutStopAudioOut(); audoutExit(); }
    video_exit();
    exit(0);
}
