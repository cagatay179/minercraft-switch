/*
 * psp_compat.h - PSPSDK API'sinin Nintendo Switch uzerinde taklidi
 *
 *   pspgu / pspgum   ->  OpenGL 3.3 core (Mesa, SDL2 penceresi icinde) + kucuk bir golgelendirici
 *   pspctrl          ->  libnx HID (Joy-Con / Pro Controller)
 *   pspaudio         ->  SDL2 ses cihazi (halka tampon + bloklayan yazma)
 *   sceKernelCreateThread -> SDL_CreateThread
 *
 * Oyun kodu (main.c) PSP'deki gibi sceGu* / sceGum* cagirmaya devam eder; bu katman cagrilari
 * dogrudan OpenGL'e cevirir. Ayrintilar psp_compat.c icinde.
 */
#ifndef PSP_COMPAT_H
#define PSP_COMPAT_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

typedef unsigned int SceSize;
typedef unsigned int SceUInt;
typedef int          SceUID;
typedef int          SceMode;

/* ---------------- tipler ---------------- */
typedef struct ScePspFVector3 { float x, y, z; } ScePspFVector3;

typedef struct SceCtrlData {
    unsigned int  TimeStamp;
    unsigned int  Buttons;
    unsigned char Lx, Ly;   /* sol analog, 0..255, orta = 128 (Ly: yukari = 0) */
    unsigned char Rx, Ry;   /* SAG analog (yalnizca Switch): ayni olcek */
} SceCtrlData;

/* ---------------- kontrol ---------------- */
#define PSP_CTRL_SELECT    0x000001
#define PSP_CTRL_START     0x000008
#define PSP_CTRL_UP        0x000010
#define PSP_CTRL_RIGHT     0x000020
#define PSP_CTRL_DOWN      0x000040
#define PSP_CTRL_LEFT      0x000080
#define PSP_CTRL_LTRIGGER  0x000100
#define PSP_CTRL_RTRIGGER  0x000200
#define PSP_CTRL_TRIANGLE  0x001000
#define PSP_CTRL_CIRCLE    0x002000
#define PSP_CTRL_CROSS     0x004000
#define PSP_CTRL_SQUARE    0x008000
#define MC_BTN_MENU        0x800000   /* Switch: + dugmesi (menu) */
#define PSP_CTRL_MODE_ANALOG 1

int  sceCtrlSetSamplingCycle(int cycle);
int  sceCtrlSetSamplingMode(int mode);
int  sceCtrlPeekBufferPositive(SceCtrlData *pad, int count);

/* ---------------- cekirdek / sistem ---------------- */
#define THREAD_ATTR_USER 0x80000000
#define THREAD_ATTR_VFPU 0x00004000
typedef int (*SceKernelThreadEntry)(SceSize args, void *argp);
typedef int (*SceKernelCallbackFunction)(int arg1, int arg2, void *arg);

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int prio, int stack, SceUInt attr, void *opt);
int    sceKernelStartThread(SceUID id, SceSize arglen, void *argp);
SceUID sceKernelCreateCallback(const char *name, SceKernelCallbackFunction func, void *arg);
int    sceKernelRegisterExitCallback(SceUID cb);
int    sceKernelSleepThreadCB(void);
void   sceKernelExitGame(void);
u64    sceKernelGetSystemTimeWide(void);   /* mikrosaniye */
void   sceKernelDcacheWritebackAll(void);
void   sceKernelDcacheWritebackRange(const void *p, unsigned int size);
int    sceIoMkdir(const char *dir, SceMode mode);
int    scePowerSetClockFrequency(int pll, int cpu, int bus);
int    sceDisplayWaitVblankStart(void);

/* ---------------- ses ---------------- */
#define PSP_AUDIO_NEXT_CHANNEL (-1)
#define PSP_AUDIO_FORMAT_STEREO 0
#define PSP_AUDIO_VOLUME_MAX 0x8000
int sceAudioChReserve(int channel, int samplecount, int format);
int sceAudioOutputPannedBlocking(int channel, int leftvol, int rightvol, void *buf);

/* ---------------- GU ---------------- */
#define GU_FALSE 0
#define GU_TRUE  1

/* durumlar */
#define GU_ALPHA_TEST   0
#define GU_DEPTH_TEST   1
#define GU_SCISSOR_TEST 2
#define GU_STENCIL_TEST 3
#define GU_BLEND        4
#define GU_CULL_FACE    5
#define GU_DITHER       6
#define GU_FOG          7
#define GU_CLIP_PLANES  8
#define GU_TEXTURE_2D   9

/* cizim ilkelleri */
#define GU_POINTS         0
#define GU_LINES          1
#define GU_LINE_STRIP     2
#define GU_TRIANGLES      3
#define GU_TRIANGLE_STRIP 4
#define GU_TRIANGLE_FAN   5
#define GU_SPRITES        6

/* kose bicimi (PSP ile ayni bit yerlesimi) */
#define GU_TEXTURE_8BIT   (1 << 0)
#define GU_TEXTURE_16BIT  (2 << 0)
#define GU_TEXTURE_32BITF (3 << 0)
#define GU_COLOR_5650     (4 << 2)
#define GU_COLOR_5551     (5 << 2)
#define GU_COLOR_4444     (6 << 2)
#define GU_COLOR_8888     (7 << 2)
#define GU_NORMAL_8BIT    (1 << 5)
#define GU_NORMAL_16BIT   (2 << 5)
#define GU_NORMAL_32BITF  (3 << 5)
#define GU_VERTEX_8BIT    (1 << 7)
#define GU_VERTEX_16BIT   (2 << 7)
#define GU_VERTEX_32BITF  (3 << 7)
#define GU_INDEX_8BIT     (1 << 11)
#define GU_INDEX_16BIT    (2 << 11)
#define GU_TRANSFORM_2D   (1 << 23)
#define GU_TRANSFORM_3D   (0)

/* matris kipleri */
#define GU_PROJECTION 0
#define GU_VIEW       1
#define GU_MODEL      2
#define GU_TEXTURE    3

/* temizleme */
#define GU_COLOR_BUFFER_BIT   1
#define GU_STENCIL_BUFFER_BIT 2
#define GU_DEPTH_BUFFER_BIT   4

/* geri kalan sabitler: oyun yalnizca bunlari kullanir (degerleri onemsiz) */
#define GU_PSM_5650 0
#define GU_PSM_5551 1
#define GU_PSM_4444 2
#define GU_PSM_8888 3
#define GU_DIRECT   0
#define GU_CW       0
#define GU_CCW      1
#define GU_SMOOTH   1
#define GU_NEAREST  0
#define GU_CLAMP    1
#define GU_TFX_MODULATE 0
#define GU_TCC_RGBA     1
#define GU_ADD      0
#define GU_SRC_ALPHA           2
#define GU_ONE_MINUS_SRC_ALPHA 3
#define GU_GREATER  4
#define GU_GEQUAL   6

void  sceGuInit(void);
void  sceGuStart(int cid, void *list);
int   sceGuFinish(void);
int   sceGuSync(int mode, int what);
void *sceGuSwapBuffers(void);
void  sceGuDisplay(int on);
void *sceGuGetMemory(int size);

void  sceGuDrawBuffer(int psm, void *fbp, int fbw);
void  sceGuDispBuffer(int w, int h, void *dbp, int dbw);
void  sceGuDepthBuffer(void *zbp, int zbw);
void  sceGuOffset(unsigned int x, unsigned int y);
void  sceGuViewport(int cx, int cy, int w, int h);
void  sceGuDepthRange(int near_, int far_);
void  sceGuScissor(int x, int y, int w, int h);
void  sceGuDepthFunc(int func);
void  sceGuFrontFace(int order);
void  sceGuShadeModel(int mode);

void  sceGuEnable(int state);
void  sceGuDisable(int state);
void  sceGuDepthMask(int mask);
void  sceGuBlendFunc(int op, int src, int dest, unsigned int srcfix, unsigned int destfix);
void  sceGuAlphaFunc(int func, int value, int mask);
void  sceGuFog(float mn, float mx, unsigned int color);
void  sceGuClearColor(unsigned int color);
void  sceGuClearDepth(unsigned int depth);
void  sceGuClear(int flags);

void  sceGuTexMode(int psm, int maxmips, int a2, int swizzle);
void  sceGuTexImage(int mipmap, int w, int h, int stride, const void *data);
void  sceGuTexFunc(int fx, int cc);
void  sceGuTexFilter(int mn, int mg);
void  sceGuTexWrap(int u, int v);
void  sceGuTexScale(float u, float v);
void  sceGuTexOffset(float u, float v);

void  sceGuDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices);

/* ---------------- GUM ---------------- */
void  sceGumMatrixMode(int mode);
void  sceGumLoadIdentity(void);
void  sceGumTranslate(const ScePspFVector3 *v);
void  sceGumScale(const ScePspFVector3 *v);
void  sceGumRotateX(float rad);
void  sceGumRotateY(float rad);
void  sceGumPerspective(float fovy_deg, float aspect, float near_, float far_);
void  sceGumDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices);

/* ---------------- Switch'e ozel: bolum mesh'leri icin GPU tamponlari ----------------
 * mc_buf_create : mesh belleginin tamamini bir GL tamponuna yukler
 * mc_draw_buf   : tamponun icinden indeksli ucgen cizer (idxOff / vtxOff: tampon basindan bayt konumu)
 * Model/gorunum/izdusum matrisleri sceGum* ile her zamanki gibi ayarlanir. */
unsigned mc_buf_create(const void *data, int bytes);
void     mc_buf_free(unsigned id);
void     mc_draw_buf(unsigned id, int vtype, int count, int idxOff, int vtxOff);

/* kayit / hata ayiklama gunlugu: sdmc:/switch/MinerCraft/log.txt */
void mc_log(const char *fmt, ...);

#ifdef __cplusplus
}
#endif
#endif
