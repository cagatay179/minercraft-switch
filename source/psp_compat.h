/* Oyunun kullandigi PSP cagrilarinin kucuk bir alt kumesi.
 * Cizim: gu.c (OpenGL ES 2), geri kalani: platform_switch.c (libnx). */
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef unsigned int SceSize;

/* ---- giris: ham Switch tuslari (main.c bunlari oyun durumuna gore PSP_CTRL_* bitlerine cevirir) ---- */
typedef struct { u32 TimeStamp, Buttons; u8 Lx, Ly, Rx, Ry; } SceCtrlData;
#define SW_A      (1u << 0)
#define SW_B      (1u << 1)
#define SW_X      (1u << 2)
#define SW_Y      (1u << 3)
#define SW_LSTICK (1u << 4)
#define SW_RSTICK (1u << 5)
#define SW_L      (1u << 6)
#define SW_R      (1u << 7)
#define SW_ZL     (1u << 8)
#define SW_ZR     (1u << 9)
#define SW_PLUS   (1u << 10)
#define SW_MINUS  (1u << 11)
#define SW_LEFT   (1u << 12)
#define SW_UP     (1u << 13)
#define SW_RIGHT  (1u << 14)
#define SW_DOWN   (1u << 15)

#define PSP_CTRL_UP       (1u << 0)
#define PSP_CTRL_DOWN     (1u << 1)
#define PSP_CTRL_LEFT     (1u << 2)
#define PSP_CTRL_RIGHT    (1u << 3)
#define PSP_CTRL_LTRIGGER (1u << 4)
#define PSP_CTRL_RTRIGGER (1u << 5)
#define PSP_CTRL_TRIANGLE (1u << 6)
#define PSP_CTRL_CIRCLE   (1u << 7)
#define PSP_CTRL_CROSS    (1u << 8)
#define PSP_CTRL_SQUARE   (1u << 9)
#define PSP_CTRL_START    (1u << 10)

void plat_input_init(void);
int sceCtrlPeekBufferPositive(SceCtrlData *pad, int n);

/* ---- sistem ---- */
void sceKernelExitGame(void);
u64 sceKernelGetSystemTimeWide(void); /* mikrosaniye */
int sceKernelCreateThread(const char *name, int (*entry)(SceSize, void *), int prio, int stack, int attr, void *opt);
int sceKernelStartThread(int id, SceSize args, void *argp);
void sceKernelDcacheWritebackAll(void);                       /* dokular degisti */
void sceKernelDcacheWritebackRange(const void *p, u32 size);  /* bu bellek degisti */
int sceIoMkdir(const char *path, int mode);

/* ---- ses ---- */
#define THREAD_ATTR_USER 0
#define PSP_AUDIO_NEXT_CHANNEL (-1)
#define PSP_AUDIO_FORMAT_STEREO 0
#define PSP_AUDIO_VOLUME_MAX 0x8000
int sceAudioChReserve(int channel, int samples, int format);
int sceAudioOutputPannedBlocking(int channel, int voll, int volr, void *buf); /* < 0: cikiliyor */

/* ---- grafik ---- */
#define GU_FALSE 0
#define GU_TRUE 1
#define GU_DIRECT 0
#define GU_PSM_8888 3
/* kose bicimi bitleri */
#define GU_TEXTURE_16BIT  (2 << 0)
#define GU_TEXTURE_32BITF (3 << 0)
#define GU_COLOR_5650     (4 << 2)
#define GU_COLOR_4444     (6 << 2)
#define GU_COLOR_8888     (7 << 2)
#define GU_VERTEX_16BIT   (2 << 7)
#define GU_VERTEX_32BITF  (3 << 7)
#define GU_INDEX_16BIT    (2 << 11)
#define GU_TRANSFORM_3D   0
#define GU_TRANSFORM_2D   (1 << 23)
/* ilkeller */
#define GU_LINES 1
#define GU_TRIANGLES 3
#define GU_SPRITES 6
/* durumlar */
#define GU_ALPHA_TEST 0
#define GU_DEPTH_TEST 1
#define GU_SCISSOR_TEST 2
#define GU_BLEND 4
#define GU_CULL_FACE 5
#define GU_FOG 7
#define GU_CLIP_PLANES 8
#define GU_TEXTURE_2D 9
#define GU_STATE_COUNT 16

#define GU_CW 0
#define GU_CCW 1
#define GU_COLOR_BUFFER_BIT 1
#define GU_DEPTH_BUFFER_BIT 4
#define GU_PROJECTION 0
#define GU_VIEW 1
#define GU_MODEL 2
#define GU_GEQUAL 7
#define GU_GREATER 6
#define GU_ADD 0
#define GU_SRC_ALPHA 2
#define GU_ONE_MINUS_SRC_ALPHA 3
#define GU_SMOOTH 1
#define GU_TFX_MODULATE 0
#define GU_TCC_RGBA 1
#define GU_NEAREST 0
#define GU_CLAMP 1

typedef struct { float x, y, z; } ScePspFVector3;

void sceGuInit(void);
void sceGuStart(int mode, void *list);
void sceGuFinish(void);
void sceGuSync(int a, int b);
void sceGuSwapBuffers(void);
void sceGuDisplay(int on);
void sceDisplayWaitVblankStart(void);
void sceGuDrawBuffer(int psm, void *p, int w);
void sceGuDispBuffer(int w, int h, void *p, int bw);
void sceGuDepthBuffer(void *p, int w);
void sceGuOffset(unsigned x, unsigned y);
void sceGuViewport(int x, int y, int w, int h);
void sceGuDepthRange(int nearz, int farz);
void sceGuScissor(int x, int y, int w, int h);
void sceGuDepthFunc(int f);
void sceGuFrontFace(int f);
void sceGuShadeModel(int m);
void sceGuBlendFunc(int op, int src, int dst, unsigned fs, unsigned fd);
void sceGuAlphaFunc(int f, int ref, int mask);
void sceGuEnable(int state);
void sceGuDisable(int state);
void sceGuDepthMask(int mask); /* PSP anlami: sifir DEGILSE derinlik yazilmaz */
void sceGuClear(int flags);
void sceGuClearColor(u32 c);
void sceGuClearDepth(unsigned d);
void sceGuFog(float nearz, float farz, u32 color);
void sceGuTexMode(int psm, int maxmips, int a2, int swizzle);
void sceGuTexImage(int mip, int w, int h, int bw, const void *p);
void sceGuTexFunc(int tfx, int tcc);
void sceGuTexFilter(int minf, int magf);
void sceGuTexWrap(int u, int v);
void sceGuTexScale(float u, float v);
void sceGuTexOffset(float u, float v);
void *sceGuGetMemory(int size);
void sceGuDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices);
void sceGumDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices);
void sceGumMatrixMode(int mode);
void sceGumLoadIdentity(void);
void sceGumPerspective(float fovy, float aspect, float nearz, float farz);
void sceGumRotateX(float a);
void sceGumRotateY(float a);
void sceGumTranslate(const ScePspFVector3 *v);
void sceGumScale(const ScePspFVector3 *v);

/* gu.c'nin platformdan istedikleri */
#define PLAT_W 1280
#define PLAT_H 720
void plat_video_init(void);
void plat_swap(void);
