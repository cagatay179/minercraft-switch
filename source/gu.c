/* PSP "GU/GUM" cizim cagrilarinin OpenGL ES 2 karsiligi. */
#include <GLES2/gl2.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "psp_compat.h"

/* ---------------- durum ---------------- */
static int st[GU_STATE_COUNT];
static int depth_mask;               /* 0 = derinlik yazilir */
static float clear_col[4];
static float fog_near = 1.0f, fog_far = 100.0f, fog_col[3];
static float mat[3][16];
static int mat_mode = GU_MODEL;
static GLenum front_face = GL_CW;

enum { A_POS, A_UV, A_COL, A_C16 };
static GLuint prog;
static GLint u_mvp, u_mv, u_uvscale, u_posscale, u_cmode, u_tex, u_usetex, u_atest, u_usefog, u_fog, u_fogcol;

/* ---------------- kare bellegi ---------------- */
#define FRAME_MEM (8 * 1024 * 1024)
static unsigned char __attribute__((aligned(16))) frame_mem[FRAME_MEM];
static int frame_used;

void *sceGuGetMemory(int size) {
    size = (size + 15) & ~15;
    if (size > FRAME_MEM) abort();
    if (frame_used + size > FRAME_MEM) frame_used = 0; /* veri cizim aninda kopyalanir: basa donmek guvenli */
    void *p = frame_mem + frame_used;
    frame_used += size;
    return p;
}

/* ---------------- dokular ---------------- */
#define MAXTEX 8
typedef struct { const unsigned char *src; int w, h, swz, dirty; GLuint id; } Tex;
static Tex texs[MAXTEX];
static int ntex, cur_tex = -1, tex_swz;

void sceKernelDcacheWritebackAll(void) { for (int i = 0; i < ntex; i++) texs[i].dirty = 1; }
void sceKernelDcacheWritebackRange(const void *p, u32 size) {
    const unsigned char *a = p, *b = a + size;
    for (int i = 0; i < ntex; i++)
        if (a < texs[i].src + (size_t)texs[i].w * texs[i].h * 4 && b > texs[i].src) texs[i].dirty = 1;
}
void sceGuTexMode(int psm, int maxmips, int a2, int swizzle) { (void)psm; (void)maxmips; (void)a2; tex_swz = swizzle; }
void sceGuTexImage(int mip, int w, int h, int bw, const void *p) {
    (void)mip; (void)bw;
    for (int i = 0; i < ntex; i++)
        if (texs[i].src == p) { cur_tex = i; return; }
    if (ntex >= MAXTEX) abort();
    Tex *t = &texs[ntex];
    t->src = p; t->w = w; t->h = h; t->swz = tex_swz; t->dirty = 1;
    glGenTextures(1, &t->id);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    cur_tex = ntex++;
}
/* PSP "swizzle" duzeni (16 bayt x 8 satirlik bloklar) duz satirlara acilir */
static void upload(Tex *t) {
    static unsigned char *lin;
    static size_t cap;
    size_t wb = (size_t)t->w * 4, need = wb * t->h;
    const unsigned char *data = t->src;
    if (t->swz) {
        if (need > cap) { free(lin); lin = malloc(need); cap = need; if (!lin) abort(); }
        const unsigned char *s = t->src;
        for (int by = 0; by < t->h / 8; by++)
            for (size_t bx = 0; bx < wb / 16; bx++)
                for (int row = 0; row < 8; row++, s += 16)
                    memcpy(lin + (size_t)(by * 8 + row) * wb + bx * 16, s, 16);
        data = lin;
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, data);
    t->dirty = 0;
}

/* ---------------- matrisler (OpenGL duzeni: sutun oncelikli) ---------------- */
static void m_identity(float *m) { memset(m, 0, 16 * sizeof(float)); m[0] = m[5] = m[10] = m[15] = 1.0f; }
static void m_mul(float *out, const float *a, const float *b) {
    float r[16];
    for (int c = 0; c < 4; c++)
        for (int i = 0; i < 4; i++)
            r[c * 4 + i] = a[i] * b[c * 4] + a[4 + i] * b[c * 4 + 1] + a[8 + i] * b[c * 4 + 2] + a[12 + i] * b[c * 4 + 3];
    memcpy(out, r, sizeof(r));
}
static void m_apply(const float *b) { m_mul(mat[mat_mode], mat[mat_mode], b); }
void sceGumMatrixMode(int mode) { mat_mode = mode; }
void sceGumLoadIdentity(void) { m_identity(mat[mat_mode]); }
void sceGumPerspective(float fovy, float aspect, float zn, float zf) {
    float f = 1.0f / tanf(fovy * 3.14159265f / 360.0f), m[16] = {0};
    m[0] = f / aspect; m[5] = f; m[10] = (zf + zn) / (zn - zf); m[11] = -1.0f; m[14] = 2.0f * zf * zn / (zn - zf);
    m_apply(m);
}
void sceGumRotateX(float a) {
    float m[16]; m_identity(m);
    m[5] = cosf(a); m[6] = sinf(a); m[9] = -sinf(a); m[10] = cosf(a);
    m_apply(m);
}
void sceGumRotateY(float a) {
    float m[16]; m_identity(m);
    m[0] = cosf(a); m[2] = -sinf(a); m[8] = sinf(a); m[10] = cosf(a);
    m_apply(m);
}
void sceGumTranslate(const ScePspFVector3 *v) {
    float m[16]; m_identity(m);
    m[12] = v->x; m[13] = v->y; m[14] = v->z;
    m_apply(m);
}
void sceGumScale(const ScePspFVector3 *v) {
    float m[16]; m_identity(m);
    m[0] = v->x; m[5] = v->y; m[10] = v->z;
    m_apply(m);
}

/* ---------------- golgelendiriciler ---------------- */
static const char *VS =
    "attribute vec3 aPos; attribute vec2 aUV; attribute vec4 aCol; attribute float aC16;\n"
    "uniform mat4 uMVP; uniform mat4 uMV; uniform vec2 uUVScale; uniform float uPosScale;\n"
    "uniform int uCMode; uniform int uUseFog; uniform vec2 uFog;\n" /* uFog: uzak, 1/(uzak-yakin) */
    "varying vec4 vCol; varying vec2 vUV; varying float vFog;\n"
    "void main() {\n"
    "  vec4 p = vec4(aPos * uPosScale, 1.0);\n"
    "  gl_Position = uMVP * p;\n"
    "  vUV = aUV * uUVScale;\n"
    "  if (uCMode == 1) {\n" /* 5650 */
    "    float c = aC16;\n"
    "    vCol = vec4(mod(c, 32.0) / 31.0, mod(floor(c / 32.0), 64.0) / 63.0, floor(c / 2048.0) / 31.0, 1.0);\n"
    "  } else if (uCMode == 2) {\n" /* 4444 */
    "    float c = aC16;\n"
    "    vCol = vec4(mod(c, 16.0), mod(floor(c / 16.0), 16.0), mod(floor(c / 256.0), 16.0), floor(c / 4096.0)) / 15.0;\n"
    "  } else vCol = aCol;\n"
    "  vFog = 1.0;\n"
    "  if (uUseFog == 1) vFog = clamp((uFog.x + (uMV * p).z) * uFog.y, 0.0, 1.0);\n"
    "}\n";
static const char *FS =
    "precision highp float;\n"
    "varying vec4 vCol; varying vec2 vUV; varying float vFog;\n"
    "uniform sampler2D uTex; uniform int uUseTex; uniform int uATest; uniform vec3 uFogCol;\n"
    "void main() {\n"
    "  vec4 c = vCol;\n"
    "  if (uUseTex == 1) c *= texture2D(uTex, vUV);\n"
    "  if (uATest == 1 && c.a <= 0.001) discard;\n"
    "  c.rgb = mix(uFogCol, c.rgb, vFog);\n"
    "  gl_FragColor = c;\n"
    "}\n";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512]; glGetShaderInfoLog(s, sizeof(log), NULL, log); printf("shader: %s\n", log); abort(); }
    return s;
}

void sceGuInit(void) {
    plat_video_init();
    prog = glCreateProgram();
    glAttachShader(prog, compile(GL_VERTEX_SHADER, VS));
    glAttachShader(prog, compile(GL_FRAGMENT_SHADER, FS));
    glBindAttribLocation(prog, A_POS, "aPos");
    glBindAttribLocation(prog, A_UV, "aUV");
    glBindAttribLocation(prog, A_COL, "aCol");
    glBindAttribLocation(prog, A_C16, "aC16");
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { char log[512]; glGetProgramInfoLog(prog, sizeof(log), NULL, log); printf("link: %s\n", log); abort(); }
    glUseProgram(prog);
#define U(v, n) v = glGetUniformLocation(prog, n)
    U(u_mvp, "uMVP"); U(u_mv, "uMV"); U(u_uvscale, "uUVScale"); U(u_posscale, "uPosScale"); U(u_cmode, "uCMode");
    U(u_tex, "uTex"); U(u_usetex, "uUseTex"); U(u_atest, "uATest"); U(u_usefog, "uUseFog"); U(u_fog, "uFog"); U(u_fogcol, "uFogCol");
#undef U
    glUniform1i(u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glViewport(0, 0, PLAT_W, PLAT_H);
    glDisable(GL_SCISSOR_TEST);
    glDepthFunc(GL_LEQUAL);              /* PSP'deki ters derinlik + GEQUAL ile ayni sonuc */
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(2.0f);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (int i = 0; i < 3; i++) m_identity(mat[i]);
}

/* ---------------- basit durum cagrilari ---------------- */
void sceGuStart(int mode, void *list) { (void)mode; (void)list; frame_used = 0; }
void sceGuFinish(void) {}
void sceGuSync(int a, int b) { (void)a; (void)b; }
void sceDisplayWaitVblankStart(void) {} /* eglSwapBuffers zaten ekrani bekler */
void sceGuSwapBuffers(void) { plat_swap(); }
void sceGuDisplay(int on) { (void)on; }
void sceGuDrawBuffer(int psm, void *p, int w) { (void)psm; (void)p; (void)w; }
void sceGuDispBuffer(int w, int h, void *p, int bw) { (void)w; (void)h; (void)p; (void)bw; }
void sceGuDepthBuffer(void *p, int w) { (void)p; (void)w; }
void sceGuOffset(unsigned x, unsigned y) { (void)x; (void)y; }
void sceGuViewport(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void sceGuDepthRange(int n, int f) { (void)n; (void)f; }
void sceGuScissor(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void sceGuDepthFunc(int f) { (void)f; }
void sceGuFrontFace(int f) { front_face = f == GU_CW ? GL_CW : GL_CCW; }
void sceGuShadeModel(int m) { (void)m; }
void sceGuBlendFunc(int op, int src, int dst, unsigned fs, unsigned fd) { (void)op; (void)src; (void)dst; (void)fs; (void)fd; }
void sceGuAlphaFunc(int f, int ref, int mask) { (void)f; (void)ref; (void)mask; }
void sceGuEnable(int s) { st[s] = 1; }
void sceGuDisable(int s) { st[s] = 0; }
void sceGuDepthMask(int mask) { depth_mask = mask; }
static void rgba(u32 c, float *o) { for (int i = 0; i < 4; i++) o[i] = ((c >> (8 * i)) & 255) / 255.0f; }
void sceGuClearColor(u32 c) { rgba(c, clear_col); }
void sceGuClearDepth(unsigned d) { (void)d; }
void sceGuClear(int flags) {
    GLbitfield bits = 0;
    if (flags & GU_COLOR_BUFFER_BIT) { glClearColor(clear_col[0], clear_col[1], clear_col[2], 1.0f); bits |= GL_COLOR_BUFFER_BIT; }
    if (flags & GU_DEPTH_BUFFER_BIT) { glDepthMask(GL_TRUE); glClearDepthf(1.0f); bits |= GL_DEPTH_BUFFER_BIT; }
    glClear(bits);
}
void sceGuFog(float n, float f, u32 color) {
    float c[4];
    fog_near = n; fog_far = f; rgba(color, c); memcpy(fog_col, c, sizeof(fog_col));
}
void sceGuTexFunc(int tfx, int tcc) { (void)tfx; (void)tcc; }
void sceGuTexFilter(int a, int b) { (void)a; (void)b; }
void sceGuTexWrap(int u, int v) { (void)u; (void)v; }
void sceGuTexScale(float u, float v) { (void)u; (void)v; }
void sceGuTexOffset(float u, float v) { (void)u; (void)v; }

/* ---------------- cizim ---------------- */
typedef struct { int uv, col, pos, stride; } Layout;
static int align_to(int v, int a) { return (v + a - 1) / a * a; }
/* PSP kose duzeni: doku, renk, konum; her alan kendi boyutuna hizalanir */
static Layout layout(int vt) {
    Layout l = {-1, -1, 0, 0};
    int off = 0, al = 1;
#define FIELD(dst, size, n) do { off = align_to(off, size); dst = off; off += (size) * (n); if ((size) > al) al = (size); } while (0)
    if (vt & 3) FIELD(l.uv, (vt & 3) == GU_TEXTURE_16BIT ? 2 : 4, 2);
    if (vt & (7 << 2)) FIELD(l.col, (vt & (7 << 2)) == GU_COLOR_8888 ? 4 : 2, 1);
    FIELD(l.pos, (vt & (3 << 7)) == GU_VERTEX_16BIT ? 2 : 4, 3);
#undef FIELD
    l.stride = align_to(off, al);
    return l;
}

static void set_common(int use_tex) {
    if (use_tex && cur_tex >= 0) {
        glBindTexture(GL_TEXTURE_2D, texs[cur_tex].id);
        if (texs[cur_tex].dirty) upload(&texs[cur_tex]);
    }
    glUniform1i(u_usetex, use_tex && cur_tex >= 0);
    glUniform1i(u_atest, st[GU_ALPHA_TEST]);
    if (st[GU_BLEND]) glEnable(GL_BLEND); else glDisable(GL_BLEND);
}

/* 2B: PSP ekrani 480x272 koordinatlarinda; doku koordinatlari texel cinsinden */
typedef struct { float x, y, z, u, v; u32 c; } V2D;
static void fetch2d(V2D *o, const unsigned char *v, int vt, const Layout *l) {
    short p[3]; memcpy(p, v + l->pos, sizeof(p));
    o->x = p[0]; o->y = p[1]; o->z = 0;
    o->u = o->v = 0;
    if (l->uv >= 0) {
        if ((vt & 3) == GU_TEXTURE_32BITF) { memcpy(&o->u, v + l->uv, 4); memcpy(&o->v, v + l->uv + 4, 4); }
        else { unsigned short t[2]; memcpy(t, v + l->uv, 4); o->u = t[0]; o->v = t[1]; }
    }
    o->c = 0xFFFFFFFF;
    if (l->col >= 0) memcpy(&o->c, v + l->col, 4);
}
static void draw2d(int prim, int vt, int count, const unsigned char *verts) {
    Layout l = layout(vt);
    int n = prim == GU_SPRITES ? count / 2 * 6 : count;
    if (n <= 0) return;
    V2D *out = sceGuGetMemory(n * (int)sizeof(V2D));
    if (prim == GU_SPRITES) {
        for (int s = 0; s < count / 2; s++) { /* iki kose = bir dikdortgen; renk ikinci koseden */
            V2D a, b;
            fetch2d(&a, verts + (size_t)(s * 2) * l.stride, vt, &l);
            fetch2d(&b, verts + (size_t)(s * 2 + 1) * l.stride, vt, &l);
            V2D q[4] = {b, b, b, b};
            q[0].x = a.x; q[0].y = a.y; q[0].u = a.u; q[0].v = a.v;
            q[1].y = a.y; q[1].v = a.v;
            q[3].x = a.x; q[3].u = a.u;
            static const int T[6] = {0, 1, 2, 0, 2, 3};
            for (int k = 0; k < 6; k++) out[s * 6 + k] = q[T[k]];
        }
    } else for (int i = 0; i < n; i++) fetch2d(&out[i], verts + (size_t)i * l.stride, vt, &l);

    static const float ORTHO[16] = {2.0f / 480, 0, 0, 0, 0, -2.0f / 272, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
    int use_tex = st[GU_TEXTURE_2D] && l.uv >= 0;
    set_common(use_tex);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glUniformMatrix4fv(u_mvp, 1, GL_FALSE, ORTHO);
    glUniform1i(u_usefog, 0);
    glUniform1i(u_cmode, 0);
    glUniform1f(u_posscale, 1.0f);
    if (cur_tex >= 0) glUniform2f(u_uvscale, 1.0f / texs[cur_tex].w, 1.0f / texs[cur_tex].h);
    glEnableVertexAttribArray(A_POS); glVertexAttribPointer(A_POS, 3, GL_FLOAT, GL_FALSE, sizeof(V2D), &out->x);
    glEnableVertexAttribArray(A_UV);  glVertexAttribPointer(A_UV, 2, GL_FLOAT, GL_FALSE, sizeof(V2D), &out->u);
    glEnableVertexAttribArray(A_COL); glVertexAttribPointer(A_COL, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V2D), &out->c);
    glDisableVertexAttribArray(A_C16);
    glDrawArrays(GL_TRIANGLES, 0, n);
}

static void draw3d(int prim, int vt, int count, const void *indices, const unsigned char *verts) {
    if (count <= 0) return;
    Layout l = layout(vt);
    float mv[16], mvp[16];
    m_mul(mv, mat[GU_VIEW], mat[GU_MODEL]);
    m_mul(mvp, mat[GU_PROJECTION], mv);
    int use_tex = st[GU_TEXTURE_2D] && l.uv >= 0;
    set_common(use_tex);
    if (st[GU_DEPTH_TEST]) { glEnable(GL_DEPTH_TEST); glDepthMask(depth_mask ? GL_FALSE : GL_TRUE); }
    else glDisable(GL_DEPTH_TEST);
    if (st[GU_CULL_FACE]) { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(front_face); }
    else glDisable(GL_CULL_FACE);
    glUniformMatrix4fv(u_mvp, 1, GL_FALSE, mvp);
    glUniformMatrix4fv(u_mv, 1, GL_FALSE, mv);
    glUniform1i(u_usefog, st[GU_FOG]);
    if (st[GU_FOG]) glUniform2f(u_fog, fog_far, 1.0f / (fog_far - fog_near > 0.001f ? fog_far - fog_near : 0.001f));
    glUniform3f(u_fogcol, fog_col[0], fog_col[1], fog_col[2]);

    int pos16 = (vt & (3 << 7)) == GU_VERTEX_16BIT;
    glUniform1f(u_posscale, pos16 ? 1.0f / 32768.0f : 1.0f);
    glEnableVertexAttribArray(A_POS);
    glVertexAttribPointer(A_POS, 3, pos16 ? GL_SHORT : GL_FLOAT, GL_FALSE, l.stride, verts + l.pos);
    if (l.uv >= 0) {
        int uv16 = (vt & 3) == GU_TEXTURE_16BIT;
        glUniform2f(u_uvscale, uv16 ? 1.0f / 32768.0f : 1.0f, uv16 ? 1.0f / 32768.0f : 1.0f);
        glEnableVertexAttribArray(A_UV);
        glVertexAttribPointer(A_UV, 2, uv16 ? GL_UNSIGNED_SHORT : GL_FLOAT, GL_FALSE, l.stride, verts + l.uv);
    } else glDisableVertexAttribArray(A_UV);
    int cf = vt & (7 << 2);
    if (l.col >= 0 && cf == GU_COLOR_8888) {
        glUniform1i(u_cmode, 0);
        glEnableVertexAttribArray(A_COL);
        glVertexAttribPointer(A_COL, 4, GL_UNSIGNED_BYTE, GL_TRUE, l.stride, verts + l.col);
        glDisableVertexAttribArray(A_C16);
    } else if (l.col >= 0) {
        glUniform1i(u_cmode, cf == GU_COLOR_5650 ? 1 : 2);
        glDisableVertexAttribArray(A_COL);
        glEnableVertexAttribArray(A_C16);
        glVertexAttribPointer(A_C16, 1, GL_UNSIGNED_SHORT, GL_FALSE, l.stride, verts + l.col);
    } else {
        glUniform1i(u_cmode, 0);
        glDisableVertexAttribArray(A_COL); glDisableVertexAttribArray(A_C16);
        glVertexAttrib4f(A_COL, 1, 1, 1, 1);
    }
    GLenum mode = prim == GU_LINES ? GL_LINES : GL_TRIANGLES;
    if (indices) glDrawElements(mode, count, GL_UNSIGNED_SHORT, indices);
    else glDrawArrays(mode, 0, count);
}

void sceGuDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices) {
    if (vtype & GU_TRANSFORM_2D) draw2d(prim, vtype, count, vertices);
    else draw3d(prim, vtype, count, indices, vertices);
}
void sceGumDrawArray(int prim, int vtype, int count, const void *indices, const void *vertices) {
    sceGuDrawArray(prim, vtype, count, indices, vertices);
}
