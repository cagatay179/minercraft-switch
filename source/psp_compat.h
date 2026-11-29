/*
 * psp_compat.c - PSPSDK API'sinin Nintendo Switch uzerinde taklidi (SDL2 + OpenGL 3.3 core + libnx)
 *
 * TASARIM NOTLARI
 *  - Cizim: PSP'deki gibi her cagri aninda calisir (GU_DIRECT). Kose verisi PSP'nin kose bicimi bitleriyle
 *    gelir; vlay() bicimden bayt konumlarini cikarir, sonra veri akis (stream) tamponuna kopyalanip cizilir.
 *  - 2D (GU_TRANSFORM_2D) cizimler 480x272'lik sanal ekranda piksel koordinatidir; doku koordinatlari TEXEL'dir.
 *    GU_SPRITES (sol-ust / sag-alt kose cifti) iki ucgene acilir.
 *  - 3D: 16 bit koseler PSP'deki gibi 1/32768 ile normalize edilir (konum: isaretli, doku: isaretsiz).
 *    PSP renk bicimleri (5650 / 4444) golgelendiricide acilir.
 *  - Derinlik: PSP ters derinlik araligi kullanir; burada standart GL (LEQUAL, temizleme = 1.0) kullanilir.
 *  - On yuz: oyun PSP'de GU_CW ve "on yuz saat yonundedir" varsayimiyla mesh uretir -> glFrontFace(GL_CW).
 *  - Dokular: sceGuTexImage(ptr,...) GL dokusuna eslenir. Oyun dokuyu degistirince sceKernelDcacheWritebackRange
 *    cagirir; bu cagri dokuyu "kirli" isaretler ve bir sonraki cizimde yeniden yuklenir.
 */
#include "psp_compat.h"

#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <SDL2/SDL.h>
#include <glad/glad.h>
#ifdef MC_SWITCH
#include <switch.h>
#endif

/* ===================================================================== gunluk */
#ifdef MC_SWITCH
#define LOG_PATH "sdmc:/switch/MinerCraft/log.txt"
#else
#define LOG_PATH "minercraft_log.txt"
#endif
static int log_started;
void mc_log(const char *fmt, ...) {
    va_list ap;
    FILE *f;
    if (!log_started) {
#ifdef MC_SWITCH
        mkdir("sdmc:/switch", 0777);
        mkdir("sdmc:/switch/MinerCraft", 0777);
#endif
        f = fopen(LOG_PATH, "w");
        log_started = 1;
    } else f = fopen(LOG_PATH, "a");
    if (!f) return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static volatile int g_quit;

void sceKernelExitGame(void) {
    g_quit = 1;
    mc_log("cikis");
    exit(0);
}

/* ===================================================================== matrisler */
/* sutun-oncelikli: m[sutun * 4 + satir]; PSP gum'daki x/y/z/w sutunlariyla ayni */
typedef struct { float m[16]; } Mat;
static Mat mats[4];
static int mmode = GU_MODEL;

static void m_ident(Mat *a) {
    memset(a->m, 0, sizeof(a->m));
    a->m[0] = a->m[5] = a->m[10] = a->m[15] = 1.0f;
}
static void m_mul(Mat *out, const Mat *a, const Mat *b) { /* out = a * b */
    Mat r;
    for (int c = 0; c < 4; c++)
        for (int rw = 0; rw < 4; rw++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a->m[k * 4 + rw] * b->m[c * 4 + k];
            r.m[c * 4 + rw] = s;
        }
    *out = r;
}
void sceGumMatrixMode(int mode) { if (mode >= 0 && mode < 4) mmode = mode; }
void sceGumLoadIdentity(void) { m_ident(&mats[mmode]); }
void sceGumTranslate(const ScePspFVector3 *v) {
    Mat t; m_ident(&t);
    t.m[12] = v->x; t.m[13] = v->y; t.m[14] = v->z;
    m_mul(&mats[mmode], &mats[mmode], &t);
}
void sceGumScale(const ScePspFVector3 *v) {
    Mat t; m_ident(&t);
    t.m[0] = v->x; t.m[5] = v->y; t.m[10] = v->z;
    m_mul(&mats[mmode], &mats[mmode], &t);
}
void sceGumRotateX(float a) {
    Mat t; m_ident(&t);
    float c = cosf(a), s = sinf(a);
    t.m[5] = c; t.m[6] = s; t.m[9] = -s; t.m[10] = c;
    m_mul(&mats[mmode], &mats[mmode], &t);
}
void sceGumRotateY(float a) {
    Mat t; m_ident(&t);
    float c = cosf(a), s = sinf(a);
    t.m[0] = c; t.m[2] = -s; t.m[8] = s; t.m[10] = c;
    m_mul(&mats[mmode], &mats[mmode], &t);
}
void sceGumPerspective(float fovy, float aspect, float n, float f) {
    Mat t; m_ident(&t);
    float ang = (fovy * 0.5f) * (3.14159265f / 180.0f);
    float cot = cosf(ang) / sinf(ang), dz = n - f;
    t.m[0] = cot / aspect;
    t.m[5] = cot;
    t.m[10] = (f + n) / dz;
    t.m[14] = 2.0f * f * n / dz;
    t.m[11] = -1.0f;
    t.m[15] = 0.0f;
    m_mul(&mats[mmode], &mats[mmode], &t);
}

/* ===================================================================== GL durumu */
#define TEX_MAX 8
typedef struct { const void *ptr; int w, h, stride; GLuint id; int dirty, alloc; } TexEnt;

static struct {
    SDL_Window *win;
    SDL_GLContext ctx;
    GLuint prog, vao, svbo;
    GLint u_mvp, u_is2d, u_colmode, u_posscale, u_texscale, u_screen, u_tex, u_texon, u_alpha, u_fogon,
          u_fognear, u_fogfar, u_fogcol;
    int tex2d, fog, alpha, cull, glcull, depthMask;
    float fogNear, fogFar, fogCol[3];
    int ok;
    TexEnt texs[TEX_MAX];
    int ntex;
    TexEnt *curtex;
    size_t soff;
} G;

#define STREAM_BYTES (8u << 20)
#define ARENA_BYTES  (8u << 20)
static u8 arena[ARENA_BYTES] __attribute__((aligned(16)));
static size_t arena_off;

static const char *VS_SRC =
    "#version 330 core\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec2 aTex;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "layout(location = 3) in float aColS;\n"
    "uniform mat4 uMVP;\n"
    "uniform int uIs2D;\n"
    "uniform int uColMode;\n"
    "uniform float uPosScale;\n"
    "uniform vec2 uTexScale;\n"
    "uniform vec2 uScreen;\n"
    "out vec4 vCol;\n"
    "out vec2 vTex;\n"
    "out float vDist;\n"
    "vec4 unpackCol(float c) {\n"
    "  if (uColMode == 1) {\n"                         /* 5650: R dusuk bitlerde */
    "    return vec4(mod(c, 32.0) / 31.0, mod(floor(c / 32.0), 64.0) / 63.0, floor(c / 2048.0) / 31.0, 1.0);\n"
    "  } else if (uColMode == 2) {\n"                  /* 4444 */
    "    return vec4(mod(c, 16.0) / 15.0, mod(floor(c / 16.0), 16.0) / 15.0,\n"
    "                mod(floor(c / 256.0), 16.0) / 15.0, floor(c / 4096.0) / 15.0);\n"
    "  }\n"                                            /* 5551 */
    "  return vec4(mod(c, 32.0) / 31.0, mod(floor(c / 32.0), 32.0) / 31.0,\n"
    "              mod(floor(c / 1024.0), 32.0) / 31.0, floor(c / 32768.0));\n"
    "}\n"
    "void main() {\n"
    "  vec3 p = aPos * uPosScale;\n"
    "  if (uIs2D != 0) {\n"
    "    gl_Position = vec4(p.x * 2.0 / uScreen.x - 1.0, 1.0 - p.y * 2.0 / uScreen.y, 0.0, 1.0);\n"
    "    vDist = 0.0;\n"
    "  } else {\n"
    "    gl_Position = uMVP * vec4(p, 1.0);\n"
    "    vDist = gl_Position.w;\n"
    "  }\n"
    "  vTex = aTex * uTexScale;\n"
    "  if (uColMode == 0) vCol = aCol;\n"
    "  else if (uColMode == 3) vCol = vec4(1.0);\n"
    "  else vCol = unpackCol(aColS);\n"
    "}\n";

static const char *FS_SRC =
    "#version 330 core\n"
    "in vec4 vCol;\n"
    "in vec2 vTex;\n"
    "in float vDist;\n"
    "uniform sampler2D uTex;\n"
    "uniform int uTexOn;\n"
    "uniform int uAlphaTest;\n"
    "uniform int uFogOn;\n"
    "uniform float uFogNear;\n"
    "uniform float uFogFar;\n"
    "uniform vec3 uFogColor;\n"
    "out vec4 oCol;\n"
    "void main() {\n"
    "  vec4 c = vCol;\n"
    "  if (uTexOn != 0) c *= texture(uTex, vTex);\n"
    "  if (uAlphaTest != 0 && c.a < 0.002) discard;\n"
    "  if (uFogOn != 0) {\n"
    "    float f = clamp((uFogFar - vDist) / (uFogFar - uFogNear), 0.0, 1.0);\n"
    "    c.rgb = mix(uFogColor, c.rgb, f);\n"
    "  }\n"
    "  oCol = c;\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        glGetShaderInfoLog(s, sizeof(log) - 1, NULL, log);
        mc_log("golgelendirici derlenemedi (%s): %s", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        return 0;
    }
    return s;
}

static void mc_fatal(const char *msg) {
    mc_log("KRITIK HATA: %s (SDL: %s)", msg, SDL_GetError());
    exit(1);
}

static void init_shaders(void) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, VS_SRC), fs = compile_shader(GL_FRAGMENT_SHADER, FS_SRC);
    GLint ok = 0;
    if (!vs || !fs) mc_fatal("golgelendirici");
    G.prog = glCreateProgram();
    glAttachShader(G.prog, vs);
    glAttachShader(G.prog, fs);
    glLinkProgram(G.prog);
    glGetProgramiv(G.prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        glGetProgramInfoLog(G.prog, sizeof(log) - 1, NULL, log);
        mc_log("program baglanamadi: %s", log);
        mc_fatal("program");
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    glUseProgram(G.prog);
#define U(n, s) G.n = glGetUniformLocation(G.prog, s)
    U(u_mvp, "uMVP"); U(u_is2d, "uIs2D"); U(u_colmode, "uColMode"); U(u_posscale, "uPosScale");
    U(u_texscale, "uTexScale"); U(u_screen, "uScreen"); U(u_tex, "uTex"); U(u_texon, "uTexOn");
    U(u_alpha, "uAlphaTest"); U(u_fogon, "uFogOn"); U(u_fognear, "uFogNear"); U(u_fogfar, "uFogFar");
    U(u_fogcol, "uFogColor");
#undef U
    glUniform1i(G.u_tex, 0);
    glUniform2f(G.u_screen, 480.0f, 272.0f);
}

/* ===================================================================== baslatma */
void sceGuInit(void) {
    static const int vers[2][2] = {{3, 3}, {4, 3}};
    int i;
    for (i = 0; i < 4; i++) m_ident(&mats[i]);
    mc_log("MinerCraft Switch portu baslatiliyor");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) mc_fatal("SDL_Init");
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
#ifdef MC_SWITCH
    G.win = SDL_CreateWindow("MinerCraft", 0, 0, 1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN);
#else
    G.win = SDL_CreateWindow("MinerCraft", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
                             SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
#endif
    if (!G.win) mc_fatal("SDL_CreateWindow");
    for (i = 0; i < 2 && !G.ctx; i++) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, vers[i][0]);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, vers[i][1]);
        G.ctx = SDL_GL_CreateContext(G.win);
        if (!G.ctx) mc_log("GL %d.%d core baglami olusturulamadi: %s", vers[i][0], vers[i][1], SDL_GetError());
    }
    if (!G.ctx) mc_fatal("GL baglami");
    SDL_GL_MakeCurrent(G.win, G.ctx);
    if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) mc_fatal("glad");
    mc_log("GL surumu: %s | GPU: %s", (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER));
    if (SDL_GL_SetSwapInterval(1) != 0) mc_log("vsync acilamadi: %s", SDL_GetError());

    init_shaders();
    glGenVertexArrays(1, &G.vao);
    glBindVertexArray(G.vao);
    glGenBuffers(1, &G.svbo);
    glBindBuffer(GL_ARRAY_BUFFER, G.svbo);
    glBufferData(GL_ARRAY_BUFFER, STREAM_BYTES, NULL, GL_STREAM_DRAW);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glClearDepth(1.0);
    glFrontFace(GL_CW);       /* oyunun mesh'leri PSP'de GU_CW icin dizilir: on yuz saat yonunde */
    glCullFace(GL_BACK);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    G.depthMask = 1;
    G.ok = 1;
    mc_log("GL hazir");
}

static void update_viewport(void) {
    int w = 1280, h = 720, vw, vh;
    SDL_GL_GetDrawableSize(G.win, &w, &h);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    vw = w; vh = w * 9 / 16;                 /* 16:9 korunur (Switch'te pencere zaten 16:9) */
    if (vh > h) { vh = h; vw = h * 16 / 9; }
    glViewport((w - vw) / 2, (h - vh) / 2, vw, vh);
}

void sceGuStart(int cid, void *list) {
    (void)cid; (void)list;
    arena_off = 0;
    update_viewport();
}
int   sceGuFinish(void) { return 0; }
int   sceGuSync(int mode, int what) { (void)mode; (void)what; return 0; }
void  sceGuDisplay(int on) { (void)on; }
int   sceDisplayWaitVblankStart(void) { return 0; } /* vsync: SDL_GL_SwapWindow */
void *sceGuSwapBuffers(void) { SDL_GL_SwapWindow(G.win); return NULL; }

void *sceGuGetMemory(int size) {
    size_t n = ((size_t)size + 15) & ~(size_t)15;
    void *p;
    if (arena_off + n > ARENA_BYTES) { mc_log("sceGuGetMemory: arena doldu, basa donuluyor"); arena_off = 0; }
    p = arena + arena_off;
    arena_off += n;
    return p;
}

/* PSP'ye ozgu ara bellek / ekran ayarlari: GL'de karsiligi yok */
void sceGuDrawBuffer(int psm, void *fbp, int fbw) { (void)psm; (void)fbp; (void)fbw; }
void sceGuDispBuffer(int w, int h, void *dbp, int dbw) { (void)w; (void)h; (void)dbp; (void)dbw; }
void sceGuDepthBuffer(void *zbp, int zbw) { (void)zbp; (void)zbw; }
void sceGuOffset(unsigned int x, unsigned int y) { (void)x; (void)y; }
void sceGuViewport(int cx, int cy, int w, int h) { (void)cx; (void)cy; (void)w; (void)h; }
void sceGuDepthRange(int n, int f) { (void)n; (void)f; }
void sceGuScissor(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void sceGuDepthFunc(int func) { (void)func; }
void sceGuShadeModel(int mode) { (void)mode; }
void sceGuFrontFace(int order) { (void)order; }   /* init'te GL_CW sabitlendi */
void sceGuTexMode(int psm, int maxmips, int a2, int swizzle) { (void)psm; (void)maxmips; (void)a2; (void)swizzle; }
void sceGuTexFunc(int fx, int cc) { (void)fx; (void)cc; }
void sceGuTexFilter(int mn, int mg) { (void)mn; (void)mg; }
void sceGuTexWrap(int u, int v) { (void)u; (void)v; }
void sceGuTexScale(float u, float v) { (void)u; (void)v; }
void sceGuTexOffset(float u, float v) { (void)u; (void)v; }
void sceGuClearDepth(unsigned int depth) { (void)depth; }
void sceGuAlphaFunc(int func, int value, int mask) { (void)func; (void)value; (void)mask; } /* hep "alfa > 0" */
void sceGuBlendFunc(int op, int src, int dest, unsigned int sf, unsigned int df) {
    (void)op; (void)sf; (void)df;
    if (src == GU_SRC_ALPHA && dest == GU_ONE_MINUS_SRC_ALPHA) glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void set_state(int s, int on) {
    switch (s) {
    case GU_DEPTH_TEST: if (on) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); break;
    case GU_BLEND:      if (on) glEnable(GL_BLEND); else glDisable(GL_BLEND); break;
    case GU_CULL_FACE:  G.cull = on; break;       /* cizim aninda uygulanir (2D'de hep kapali) */
    case GU_TEXTURE_2D: G.tex2d = on; break;
    case GU_FOG:        G.fog = on; break;
    case GU_ALPHA_TEST: G.alpha = on; break;
    default: break;
    }
}
void sceGuEnable(int s) { set_state(s, 1); }
void sceGuDisable(int s) { set_state(s, 0); }
void sceGuDepthMask(int mask) {      /* PSP: GU_TRUE = derinlik YAZMA kapali */
    G.depthMask = !mask;
    glDepthMask(G.depthMask ? GL_TRUE : GL_FALSE);
}
void sceGuFog(float mn, float mx, unsigned int c) {
    G.fogNear = mn; G.fogFar = mx;
    G.fogCol[0] = (c & 255) / 255.0f;
    G.fogCol[1] = ((c >> 8) & 255) / 255.0f;
    G.fogCol[2] = ((c >> 16) & 255) / 255.0f;
}
void sceGuClearColor(unsigned int c) {
    glClearColor((c & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, ((c >> 16) & 255) / 255.0f, ((c >> 24) & 255) / 255.0f);
}
void sceGuClear(int flags) {
    GLbitfield m = 0;
    if (flags & GU_COLOR_BUFFER_BIT) m |= GL_COLOR_BUFFER_BIT;
    if (flags & GU_DEPTH_BUFFER_BIT) { m |= GL_DEPTH_BUFFER_BIT; glDepthMask(GL_TRUE); }
    if (m) glClear(m);
    glDepthMask(G.depthMask ? GL_TRUE : GL_FALSE);
}

/* ===================================================================== dokular */
void sceGuTexImage(int mipmap, int w, int h, int stride, const void *data) {
    TexEnt *e = NULL;
    int i;
    (void)mipmap;
    for (i = 0; i < G.ntex; i++) if (G.texs[i].ptr == data) { e = &G.texs[i]; break; }
    if (!e) {
        if (G.ntex >= TEX_MAX) { mc_log("doku tablosu dolu"); e = &G.texs[0]; e->alloc = 0; }
        else {
            e = &G.texs[G.ntex++];
            memset(e, 0, sizeof(*e));
            glGenTextures(1, &e->id);
            glBindTexture(GL_TEXTURE_2D, e->id);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        e->ptr = data;
        e->dirty = 1;
    }
    if (e->w != w || e->h != h) { e->alloc = 0; e->dirty = 1; }
    e->w = w; e->h = h; e->stride = stride;
    G.curtex = e;
}

static void tex_bind(TexEnt *e) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, e->id);
    if (e->dirty) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, e->stride == e->w ? 0 : e->stride);
        if (!e->alloc) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, e->w, e->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, e->ptr);
            e->alloc = 1;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, e->w, e->h, GL_RGBA, GL_UNSIGNED_BYTE, e->ptr);
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        e->dirty = 0;
    }
}

void sceKernelDcacheWritebackAll(void) {
    for (int i = 0; i < G.ntex; i++) G.texs[i].dirty = 1;
}
void sceKernelDcacheWritebackRange(const void *p, unsigned int size) {
    const u8 *a = (const u8 *)p, *b = a + size;
    for (int i = 0; i < G.ntex; i++) {
        const u8 *ta = (const u8 *)G.texs[i].ptr, *tb = ta + (size_t)G.texs[i].stride * G.texs[i].h * 4;
        if (a < tb && b > ta) G.texs[i].dirty = 1;
    }
}

/* ===================================================================== kose bicimi */
typedef struct { int stride, texOff, colOff, posOff, texT, colT, posT; } VLay;

static void vlay(int vt, VLay *l) {
    int off = 0, maxal = 1, sz;
    l->texT = vt & 3; l->colT = (vt >> 2) & 7; l->posT = (vt >> 7) & 3;
    int nt = (vt >> 5) & 3;
    l->texOff = l->colOff = l->posOff = -1;
    if (l->texT) {
        sz = l->texT == 1 ? 1 : (l->texT == 2 ? 2 : 4);
        off = (off + sz - 1) & ~(sz - 1); l->texOff = off; off += sz * 2;
        if (sz > maxal) maxal = sz;
    }
    if (l->colT) {
        sz = l->colT == 7 ? 4 : 2;
        off = (off + sz - 1) & ~(sz - 1); l->colOff = off; off += sz;
        if (sz > maxal) maxal = sz;
    }
    if (nt) {
        sz = nt == 1 ? 1 : (nt == 2 ? 2 : 4);
        off = (off + sz - 1) & ~(sz - 1); off += sz * 3;
        if (sz > maxal) maxal = sz;
    }
    if (l->posT) {
        sz = l->posT == 1 ? 1 : (l->posT == 2 ? 2 : 4);
        off = (off + sz - 1) & ~(sz - 1); l->posOff = off; off += sz * 3;
        if (sz > maxal) maxal = sz;
    }
    l->stride = (off + maxal - 1) & ~(maxal - 1);
}

static void rd_pos(const u8 *v, const VLay *l, float *x, float *y) {
    const u8 *q = v + l->posOff;
    if (l->posT == 1) { *x = (float)(int8_t)q[0]; *y = (float)(int8_t)q[1]; }
    else if (l->posT == 2) { int16_t a, b; memcpy(&a, q, 2); memcpy(&b, q + 2, 2); *x = a; *y = b; }
    else { memcpy(x, q, 4); memcpy(y, q + 4, 4); }
}
static void rd_uv(const u8 *v, const VLay *l, float *u, float *w) {
    const u8 *q = v + l->texOff;
    if (l->texOff < 0) { *u = *w = 0; return; }
    if (l->texT == 1) { *u = q[0]; *w = q[1]; }
    else if (l->texT == 2) { uint16_t a, b; memcpy(&a, q, 2); memcpy(&b, q + 2, 2); *u = a; *w = b; }
    else { memcpy(u, q, 4); memcpy(w, q + 4, 4); }
}
static u32 rd_col(const u8 *v, const VLay *l) {
    u32 c = 0xFFFFFFFFu;
    if (l->colT == 7) memcpy(&c, v + l->colOff, 4);
    return c;
}

/* ===================================================================== cizim */
static size_t stream_put(const void *data, size_t bytes) {
    size_t a = (G.soff + 15) & ~(size_t)15;
    glBindBuffer(GL_ARRAY_BUFFER, G.svbo);
    if (a + bytes > STREAM_BYTES) {          /* tampon doldu: eskisini birak (orphan), basa don */
        glBufferData(GL_ARRAY_BUFFER, STREAM_BYTES, NULL, GL_STREAM_DRAW);
        a = 0;
    }
    glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)a, (GLsizeiptr)bytes, data);
    G.soff = a + bytes;
    return a;
}

/* ilgili GL tamponu GL_ARRAY_BUFFER olarak bagli olmali; base: tampondaki ilk kosenin bayt konumu */
static void setup_draw(int vt, size_t base, const VLay *l) {
    int is2d = (vt & GU_TRANSFORM_2D) != 0, cm = 3;
    int texOn = G.tex2d && l->texOff >= 0 && G.curtex != NULL;
    float ps = 1.0f, tsx = 1.0f, tsy = 1.0f;
    GLsizei stride = (GLsizei)l->stride;
    static const GLenum PT[4] = {0, GL_BYTE, GL_SHORT, GL_FLOAT};
    static const GLenum TT[4] = {0, GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT, GL_FLOAT};

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, PT[l->posT ? l->posT : 3], GL_FALSE, stride, (const void *)(uintptr_t)(base + (l->posOff < 0 ? 0 : l->posOff)));
    if (l->texOff >= 0) {
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, TT[l->texT], GL_FALSE, stride, (const void *)(uintptr_t)(base + l->texOff));
    } else {
        glDisableVertexAttribArray(1);
        glVertexAttrib2f(1, 0.0f, 0.0f);
    }
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    if (l->colT == 7) {
        cm = 0;
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (const void *)(uintptr_t)(base + l->colOff));
    } else if (l->colT >= 4 && l->colT <= 6) {
        cm = l->colT == 4 ? 1 : (l->colT == 6 ? 2 : 4);
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 1, GL_UNSIGNED_SHORT, GL_FALSE, stride, (const void *)(uintptr_t)(base + l->colOff));
    }
    /* olcekler */
    if (!is2d) {
        ps = l->posT == 2 ? 1.0f / 32768.0f : (l->posT == 1 ? 1.0f / 128.0f : 1.0f);
        if (l->texT == 2) tsx = tsy = 1.0f / 32768.0f;
        else if (l->texT == 1) tsx = tsy = 1.0f / 128.0f;
    } else if (texOn) {
        tsx = 1.0f / (float)G.curtex->w;   /* 2D'de doku koordinati TEXEL */
        tsy = 1.0f / (float)G.curtex->h;
    }
    glUniform1f(G.u_posscale, ps);
    glUniform2f(G.u_texscale, tsx, tsy);
    glUniform1i(G.u_colmode, cm);
    glUniform1i(G.u_is2d, is2d);
    glUniform1i(G.u_texon, texOn);
    glUniform1i(G.u_alpha, G.alpha);
    glUniform1i(G.u_fogon, G.fog && !is2d);
    if (G.fog && !is2d) {
        glUniform1f(G.u_fognear, G.fogNear);
        glUniform1f(G.u_fogfar, G.fogFar);
        glUniform3fv(G.u_fogcol, 1, G.fogCol);
    }
    if (texOn) tex_bind(G.curtex);
    if (!is2d) {
        Mat pv, mvp;
        m_mul(&pv, &mats[GU_PROJECTION], &mats[GU_VIEW]);
        m_mul(&mvp, &pv, &mats[GU_MODEL]);
        glUniformMatrix4fv(G.u_mvp, 1, GL_FALSE, mvp.m);
    }
    {   /* geri yuz eleme: yalnizca 3D'de */
        int want = !is2d && G.cull;
        if (want != G.glcull) { if (want) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); G.glcull = want; }
    }
}

static GLenum gl_prim(int prim) {
    switch (prim) {
    case GU_POINTS: return GL_POINTS;
    case GU_LINES: return GL_LINES;
    case GU_LINE_STRIP: return GL_LINE_STRIP;
    case GU_TRIANGLE_STRIP: return GL_TRIANGLE_STRIP;
    case GU_TRIANGLE_FAN: return GL_TRIANGLE_FAN;
    default: return GL_TRIANGLES;
    }
}

typedef struct { float u, v; u32 c; float x, y, z; } CV;   /* doku + renk + konum(float) */
typedef struct { u32 c; float x, y, z; } CVN;              /* renk + konum(float) */
static u8 *spr_buf;
static size_t spr_cap;

static void draw_verts(int prim, int vt, int count, const void *verts);

/* GU_SPRITES: (sol-ust, sag-alt) kose ciftleri -> iki ucgen */
static void draw_sprites(int vt, int count, const void *verts) {
    VLay l;
    int n = count / 2, hastex, nvt, i;
    size_t vs, need;
    u8 *o;
    vlay(vt, &l);
    hastex = l.texOff >= 0;
    vs = hastex ? sizeof(CV) : sizeof(CVN);
    need = (size_t)n * 6 * vs;
    if (need > spr_cap) {
        free(spr_buf);
        spr_buf = (u8 *)malloc(need);
        spr_cap = spr_buf ? need : 0;
        if (!spr_buf) return;
    }
    o = spr_buf;
    for (i = 0; i < n; i++) {
        const u8 *a = (const u8 *)verts + (size_t)(2 * i) * l.stride, *b = a + l.stride;
        float x0, y0, x1, y1, u0, v0, u1, v1;
        u32 c = rd_col(b, &l);
        static const int QX[6] = {0, 1, 1, 0, 1, 0}, QY[6] = {0, 0, 1, 0, 1, 1};
        rd_pos(a, &l, &x0, &y0); rd_pos(b, &l, &x1, &y1);
        rd_uv(a, &l, &u0, &v0);  rd_uv(b, &l, &u1, &v1);
        for (int k = 0; k < 6; k++) {
            float x = QX[k] ? x1 : x0, y = QY[k] ? y1 : y0;
            if (hastex) {
                CV q = { QX[k] ? u1 : u0, QY[k] ? v1 : v0, c, x, y, 0.0f };
                memcpy(o, &q, sizeof(q));
            } else {
                CVN q = { c, x, y, 0.0f };
                memcpy(o, &q, sizeof(q));
            }
            o += vs;
        }
    }
    nvt = (hastex ? GU_TEXTURE_32BITF : 0) | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D;
    draw_verts(GU_TRIANGLES, nvt, n * 6, spr_buf);
}

static void draw_verts(int prim, int vt, int count, const void *verts) {
    VLay l;
    size_t bytes, base;
    if (!G.ok || count <= 0 || !verts) return;
    if (prim == GU_SPRITES) { draw_sprites(vt, count, verts); return; }
    vlay(vt, &l);
    if (l.posOff < 0) return;
    bytes = (size_t)count * l.stride;
    if (bytes > STREAM_BYTES) { mc_log("cizim cok buyuk: %d kose", count); return; }
    base = stream_put(verts, bytes);
    setup_draw(vt, base, &l);
    glDrawArrays(gl_prim(prim), 0, count);
}

void sceGuDrawArray(int prim, int vt, int count, const void *indices, const void *verts) {
    static int warned;
    if (indices) {
        if (!warned) { mc_log("uyari: bellekten indeksli cizim desteklenmiyor (mc_draw_buf kullanin)"); warned = 1; }
        return;
    }
    draw_verts(prim, vt, count, verts);
}
void sceGumDrawArray(int prim, int vt, int count, const void *indices, const void *verts) {
    sceGuDrawArray(prim, vt, count, indices, verts);
}

/* ---- GPU'da kalici bolum mesh'leri ---- */
unsigned mc_buf_create(const void *data, int bytes) {
    GLuint b = 0;
    if (!G.ok) return 0;
    glGenBuffers(1, &b);
    glBindBuffer(GL_ARRAY_BUFFER, b);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, GL_STATIC_DRAW);
    return b;
}
void mc_buf_free(unsigned id) {
    GLuint b = id;
    if (G.ok && b) glDeleteBuffers(1, &b);
}
void mc_draw_buf(unsigned id, int vt, int count, int idxOff, int vtxOff) {
    VLay l;
    if (!G.ok || !id || count <= 0) return;
    vlay(vt, &l);
    glBindBuffer(GL_ARRAY_BUFFER, id);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, id);
    setup_draw(vt, (size_t)vtxOff, &l);
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)idxOff);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

/* ===================================================================== zaman / sistem */
u64 sceKernelGetSystemTimeWide(void) {
    u64 c = SDL_GetPerformanceCounter(), f = SDL_GetPerformanceFrequency();
    return (c / f) * 1000000ull + (c % f) * 1000000ull / f;
}
int sceIoMkdir(const char *dir, SceMode mode) { (void)dir; (void)mode; return 0; } /* main.c mkdir() kullanir */
int scePowerSetClockFrequency(int pll, int cpu, int bus) { (void)pll; (void)cpu; (void)bus; return 0; }
SceUID sceKernelCreateCallback(const char *name, SceKernelCallbackFunction func, void *arg) {
    (void)name; (void)func; (void)arg; return 1;
}
int sceKernelRegisterExitCallback(SceUID cb) { (void)cb; return 0; }
int sceKernelSleepThreadCB(void) { return 0; }

/* ===================================================================== is parcaciklari */
typedef struct { SceKernelThreadEntry fn; SceSize arglen; void *argp; SDL_Thread *t; int used; } KThread;
static KThread kth[8];

static int thread_main(void *p) {
    KThread *k = (KThread *)p;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    return k->fn(k->arglen, k->argp);
}
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int prio, int stack, SceUInt attr, void *opt) {
    (void)name; (void)prio; (void)stack; (void)attr; (void)opt;
    for (int i = 0; i < 8; i++)
        if (!kth[i].used) { kth[i].used = 1; kth[i].fn = entry; kth[i].t = NULL; return i; }
    return -1;
}
int sceKernelStartThread(SceUID id, SceSize arglen, void *argp) {
    if (id < 0 || id >= 8 || !kth[id].used) return -1;
    kth[id].arglen = arglen; kth[id].argp = argp;
    kth[id].t = SDL_CreateThread(thread_main, "mc_thread", &kth[id]);
    if (!kth[id].t) { mc_log("is parcacigi baslatilamadi: %s", SDL_GetError()); return -1; }
    SDL_DetachThread(kth[id].t);
    return 0;
}

/* ===================================================================== ses */
static SDL_AudioDeviceID adev;
static u8 aring[16384];
static int ar_rd, ar_wr, ar_fill, a_block;

static void SDLCALL audio_cb(void *ud, Uint8 *stream, int len) {
    int n = len < ar_fill ? len : ar_fill, first = (int)sizeof(aring) - ar_rd;
    (void)ud;
    if (first > n) first = n;
    memcpy(stream, aring + ar_rd, (size_t)first);
    if (n > first) memcpy(stream + first, aring, (size_t)(n - first));
    ar_rd = (ar_rd + n) % (int)sizeof(aring);
    ar_fill -= n;
    if (n < len) memset(stream + n, 0, (size_t)(len - n));
}

int sceAudioChReserve(int channel, int samplecount, int format) {
    SDL_AudioSpec want, have;
    (void)channel; (void)format;
    if (adev) return 0;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { mc_log("ses baslatilamadi: %s", SDL_GetError()); return -1; }
    SDL_zero(want);
    want.freq = 22050;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = audio_cb;
    adev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);   /* 0: SDL gerekirse kendisi donusturur */
    if (!adev) { mc_log("ses cihazi acilamadi: %s", SDL_GetError()); return -1; }
    a_block = samplecount * 4;                               /* 16 bit stereo */
    if (a_block <= 0 || a_block * 4 > (int)sizeof(aring)) a_block = 2048;
    SDL_PauseAudioDevice(adev, 0);
    mc_log("ses hazir (%d Hz)", have.freq);
    return 0;
}

int sceAudioOutputPannedBlocking(int channel, int lv, int rv, void *buf) {
    const int limit = a_block * 4;
    (void)channel; (void)lv; (void)rv;
    if (!adev || g_quit) { SDL_Delay(30); return 0; }
    for (;;) {                                   /* tampon dolu: bosalana kadar bekle (bloklayan yazma) */
        int ok;
        SDL_LockAudioDevice(adev);
        ok = ar_fill + a_block <= limit;
        SDL_UnlockAudioDevice(adev);
        if (ok || g_quit) break;
        SDL_Delay(2);
    }
    SDL_LockAudioDevice(adev);
    {
        int first = (int)sizeof(aring) - ar_wr;
        if (first > a_block) first = a_block;
        memcpy(aring + ar_wr, buf, (size_t)first);
        if (a_block > first) memcpy(aring, (const u8 *)buf + first, (size_t)(a_block - first));
        ar_wr = (ar_wr + a_block) % (int)sizeof(aring);
        ar_fill += a_block;
    }
    SDL_UnlockAudioDevice(adev);
    return 0;
}

/* ===================================================================== giris */
int sceCtrlSetSamplingCycle(int cycle) { (void)cycle; return 0; }
int sceCtrlSetSamplingMode(int mode) { (void)mode; return 0; }

#ifdef MC_SWITCH
static PadState g_pad;
static int g_pad_init;

static unsigned char stick_axis(int v, int invert) {
    int a = 128 + (int)((long long)(invert ? -v : v) * 127 / 32767);
    return (unsigned char)(a < 0 ? 0 : (a > 255 ? 255 : a));
}

/*
 * TUS ESLEMESI (Switch -> PSP)
 *   Sol analog        -> yuru                      Sag analog       -> bakis
 *   B (alt)           -> X   (onay)                A (sag)          -> DAIRE + START (zipla / geri)
 *   Y (sol)           -> KARE                      X (ust)          -> UCGEN (envanter)
 *   ZL / L            -> L  (blok koy / etkilesim) ZR / R           -> R  (kir / saldir)
 *   D-Pad             -> D-Pad                     Sol analog basma -> D-Pad YUKARI (kosu ac/kapat)
 *   Sag analog basma  -> D-Pad ASAGI (comel)       -  (eksi)        -> SELECT
 *   +  (arti)         -> menu
 */
int sceCtrlPeekBufferPositive(SceCtrlData *pad, int count) {
    u64 k;
    u32 b = 0;
    HidAnalogStickState l, r;
    SDL_Event ev;
    (void)count;
    if (!g_pad_init) {
        padConfigureInput(1, HidNpadStyleSet_NpadStandard);
        padInitializeDefault(&g_pad);
        g_pad_init = 1;
    }
    while (SDL_PollEvent(&ev)) { /* pencere olaylarini isle */ }
    if (!appletMainLoop()) sceKernelExitGame();
    padUpdate(&g_pad);
    k = padGetButtons(&g_pad);
    l = padGetStickPos(&g_pad, 0);
    r = padGetStickPos(&g_pad, 1);

    if (k & HidNpadButton_B)      b |= PSP_CTRL_CROSS;
    if (k & HidNpadButton_A)      b |= PSP_CTRL_CIRCLE | PSP_CTRL_START;
    if (k & HidNpadButton_Y)      b |= PSP_CTRL_SQUARE;
    if (k & HidNpadButton_X)      b |= PSP_CTRL_TRIANGLE;
    if (k & (HidNpadButton_ZL | HidNpadButton_L)) b |= PSP_CTRL_LTRIGGER;
    if (k & (HidNpadButton_ZR | HidNpadButton_R)) b |= PSP_CTRL_RTRIGGER;
    if (k & HidNpadButton_Up)     b |= PSP_CTRL_UP;
    if (k & HidNpadButton_Down)   b |= PSP_CTRL_DOWN;
    if (k & HidNpadButton_Left)   b |= PSP_CTRL_LEFT;
    if (k & HidNpadButton_Right)  b |= PSP_CTRL_RIGHT;
    if (k & HidNpadButton_StickL) b |= PSP_CTRL_UP;
    if (k & HidNpadButton_StickR) b |= PSP_CTRL_DOWN;
    if (k & HidNpadButton_Minus)  b |= PSP_CTRL_SELECT;
    if (k & HidNpadButton_Plus)   b |= MC_BTN_MENU;

    pad->TimeStamp = 0;
    pad->Buttons = b;
    pad->Lx = stick_axis(l.x, 0);
    pad->Ly = stick_axis(l.y, 1);   /* PSP: yukari = 0 */
    pad->Rx = stick_axis(r.x, 0);
    pad->Ry = stick_axis(r.y, 1);
    return 1;
}
#else
int sceCtrlPeekBufferPositive(SceCtrlData *pad, int count) {
    SDL_Event ev;
    (void)count;
    while (SDL_PollEvent(&ev)) if (ev.type == SDL_QUIT) sceKernelExitGame();
    memset(pad, 0, sizeof(*pad));
    pad->Lx = pad->Ly = pad->Rx = pad->Ry = 128;
    return 1;
}
#endif
