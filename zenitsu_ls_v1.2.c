// Zenitsu Thunder - efek petir overlay untuk Long Sword (MHGU, Forge plugin)
// Menggambar petir kuning-putih di layar saat tombol serangan ditekan.
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint16_t major, minor, patch; char name[64]; } ForgeInfo;
typedef struct { uint32_t words[6]; } ForgeHook;
typedef struct { float x, y; } ImVec2;
typedef struct { float x, y, z; } Vec3;
typedef uintptr_t (*CameraFunction)(uintptr_t, uintptr_t);
typedef uintptr_t (*PlayerGetter)(uintptr_t);
struct ImDrawList;

#ifndef HOSTTEST
extern uintptr_t forge_mem_getMainTextAddr(void);
extern ForgeHook forge_hook_create(void *, void *, void *);
extern void forge_log(int, const char *, ...);
#define forge_log_trace(...) forge_log(1, __VA_ARGS__)
extern bool forge_input_isPressed(int button);
extern bool forge_input_isDown(int button);
extern struct ImDrawList *igGetBackgroundDrawList_Nil(void);
extern void ImDrawList_AddLine(struct ImDrawList *, ImVec2 a, ImVec2 b, uint32_t col, float thickness);
extern void ImDrawList_AddCircleFilled(struct ImDrawList *, ImVec2 c, float r, uint32_t col, int seg);
extern const float *igGetMainViewport(void);
extern bool igCollapsingHeader_TreeNodeFlags(const char *, int);
extern bool igCheckbox(const char *, bool *);
extern bool igButton(const char *, ImVec2);
extern bool igSliderFloat(const char *, float *, float, float, const char *, int);
extern void igTextUnformatted(const char *, const char *);
#else
extern struct ImDrawList *igGetBackgroundDrawList_Nil(void);
extern void ImDrawList_AddLine(struct ImDrawList *, ImVec2 a, ImVec2 b, uint32_t col, float thickness);
extern void ImDrawList_AddCircleFilled(struct ImDrawList *, ImVec2 c, float r, uint32_t col, int seg);
extern void forge_log(int, const char *, ...);
extern void forge_log_trace(const char *, ...);
extern uintptr_t forge_mem_getMainTextAddr(void);
extern ForgeHook forge_hook_create(void *, void *, void *);
#endif

enum { VIEW = 0x1c33c, PROJECTION = 0x1c358, GET_LOCAL_PLAYER = 0x2772c4, PLAYER_MANAGER = 0x1885b58,
       ACTOR_POSITION = 0x40, ACTOR_ORIENTATION = 0x50,
       CAMERA_FAR = 0x30, CAMERA_NEAR = 0x34, CAMERA_ASPECT = 0x38, CAMERA_FOV = 0x3c,
       CAMERA_EYE = 0x40, CAMERA_UP = 0x50, CAMERA_TARGET = 0x60 };
enum { BTN_A = 0, BTN_X = 2, BTN_Y = 3 };

static uintptr_t base, camera_ptr;
static bool attempted, compatible;
static int reason;            // 0 belum jalan,1 base null,2 player,3 view,4 projection,5 hook gagal,6 ok
static unsigned update_count, trigger_count, draw_count;
static uintptr_t last_player;
static CameraFunction original_view, original_projection;
static bool enabled = true, mirror_x = false, use_y = false;
static float intensity = 1.f, length_scale = 1.f, bolt_time;
static unsigned rng_state = 2463534242u, flicker_tick;
static float since_regen, elapsed_total;
#define MAX_BOLTS 5
#define SEGS 9
static Vec3 bolt[MAX_BOLTS][SEGS + 1];
static Vec3 branch[MAX_BOLTS][4];

// ---- matematika tanpa libc ----
static float fabsf_(float x) { return x < 0 ? -x : x; }
static float sqrtf_(float x) { if (x <= 0) return 0; float g = x > 1 ? x * .5f : 1.f; for (int i = 0; i < 12; ++i) g = .5f * (g + x / g); return g; }
static float sinf_(float x)
{
    const float pi = 3.14159265f;
    while (x > pi) x -= 2 * pi;
    while (x < -pi) x += 2 * pi;
    const float b = 4 / pi, c = -4 / (pi * pi);
    float y = b * x + c * x * fabsf_(x);
    return .225f * (y * fabsf_(y) - y) + y;
}
static float cosf_(float x) { return sinf_(x + 1.57079633f); }
static float tanf_(float x) { return sinf_(x) / cosf_(x); }
static float rnd(void) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 17; rng_state ^= rng_state << 5; return (rng_state & 0xffffff) / 16777216.f; }
static float rr(float a, float b) { return a + (b - a) * rnd(); }
static Vec3 vsub(Vec3 a, Vec3 b) { return (Vec3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static Vec3 vadd(Vec3 a, Vec3 b) { return (Vec3){a.x + b.x, a.y + b.y, a.z + b.z}; }
static Vec3 vmul(Vec3 a, float s) { return (Vec3){a.x * s, a.y * s, a.z * s}; }
static float vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 vcross(Vec3 a, Vec3 b) { return (Vec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static Vec3 vnorm(Vec3 a) { float l = sqrtf_(vdot(a, a)); return l > 1e-6f ? vmul(a, 1.f / l) : a; }
static Vec3 vec_at(uintptr_t p) { return *(const Vec3 *)p; }
static float real(uintptr_t p) { return *(const float *)p; }
static uint32_t word(uintptr_t p) { return *(const uint32_t *)p; }

// ---- kamera: hanya menangkap pointer, tidak mengubah apa pun ----
static uintptr_t view_hook(uintptr_t out, uintptr_t cam)
{
    if (cam && real(cam + CAMERA_ASPECT) > 1.15f && real(cam + CAMERA_ASPECT) < 5.f && real(cam + CAMERA_FAR) >= 10000.f) camera_ptr = cam;
    return original_view(out, cam);
}
static uintptr_t projection_hook(uintptr_t out, uintptr_t cam) { return original_projection(out, cam); }

static bool matching_code(unsigned off, uint32_t a, uint32_t b) { return word(base + off) == a && word(base + off + 4) == b; }

// Diagnostic probe: report the exact words found in this executable before
// deciding whether the known hook signatures are safe to use.
static void log_code_probe(const char *label, unsigned off)
{
    const uint32_t a = word(base + off);
    const uint32_t b = word(base + off + 4);
    forge_log(3, "[ZenitsuLS] probe %s @+0x%08lx: %08lx %08lx",
              label, (unsigned long)off, (unsigned long)a, (unsigned long)b);
}

static void setup(void)
{
    attempted = true;
    base = forge_mem_getMainTextAddr();
    if (!base) { reason = 1; forge_log(3, "[ZenitsuLS] main text base null"); return; }

    // Log all three signatures in one run. A mismatch remains a hard stop:
    // do not install a hook against an unverified executable.
    log_code_probe("GET_LOCAL_PLAYER", GET_LOCAL_PLAYER);
    log_code_probe("VIEW", VIEW);
    log_code_probe("PROJECTION", PROJECTION);

    if (!matching_code(GET_LOCAL_PLAYER, 0xe92d4010, 0xe1a04000)) { reason = 2; forge_log(3, "[ZenitsuLS] GET_LOCAL_PLAYER mismatch; hooks disabled"); return; }
    if (!matching_code(VIEW, 0xe92d4800, 0xe281c040)) { reason = 3; forge_log(3, "[ZenitsuLS] VIEW mismatch; hooks disabled"); return; }
    if (!matching_code(PROJECTION, 0xe92d4800, 0xed911a0f)) { reason = 4; forge_log(3, "[ZenitsuLS] PROJECTION mismatch; hooks disabled"); return; }

    forge_hook_create((void *)(base + VIEW), view_hook, &original_view);
    forge_hook_create((void *)(base + PROJECTION), projection_hook, &original_projection);
    compatible = original_view && original_projection;
    reason = compatible ? 6 : 5;
    forge_log(3, "[ZenitsuLS] %s", compatible ? "Ready" : "Hook failed");
}

static uintptr_t local_player(void)
{
    const uintptr_t m = word(base + PLAYER_MANAGER);
    return m ? ((PlayerGetter)(base + GET_LOCAL_PLAYER))(m) : 0;
}

// ---- petir ----
static Vec3 g_origin, g_fwd, g_right;
static float g_unit = 1.f;

static void jag(Vec3 a, Vec3 b, Vec3 *out, int n, float amp, Vec3 side, Vec3 up)
{
    for (int i = 0; i <= n; ++i) {
        float t = (float)i / (float)n;
        Vec3 p = vadd(vmul(a, 1 - t), vmul(b, t));
        float f = (i == 0 || i == n) ? 0.f : 1.f;
        p = vadd(p, vadd(vmul(side, rr(-amp, amp) * f), vmul(up, rr(-amp, amp) * f * .6f)));
        out[i] = p;
    }
}
static void regenerate(void)
{
    const Vec3 up = {0, 1, 0};
    for (int k = 0; k < MAX_BOLTS; ++k) {
        // kipas melintang di depan pemain: dari kanan-atas ke kiri-bawah, seperti sabetan
        float t = (float)k / (float)(MAX_BOLTS - 1);
        float lat = (1.f - 2.f * t) * 2.1f * g_unit * length_scale + rr(-.25f, .25f) * g_unit;
        float hgt = (1.9f - 1.3f * t) * g_unit + rr(-.2f, .2f) * g_unit;
        Vec3 start = vadd(g_origin, vadd(vmul(up, rr(1.0f, 1.3f) * g_unit), vmul(g_right, rr(-.15f, .15f) * g_unit)));
        Vec3 end = vadd(g_origin, vadd(vmul(g_fwd, rr(1.2f, 2.2f) * g_unit), vadd(vmul(g_right, lat), vmul(up, hgt))));
        jag(start, end, bolt[k], SEGS, 0.16f * g_unit * length_scale, g_right, up);
        int at = 2 + (int)(rnd() * 4.f);
        Vec3 bs = bolt[k][at];
        Vec3 be = vadd(bs, vadd(vmul(g_right, rr(-.8f, .8f) * g_unit), vmul(up, rr(-.6f, .6f) * g_unit)));
        jag(bs, be, branch[k], 3, 0.07f * g_unit, g_right, up);
    }
}

static bool project(Vec3 p, Vec3 eye, Vec3 s, Vec3 u, Vec3 f, float tanh_, float aspect, float near_, float W, float H, ImVec2 *out)
{
    Vec3 d = vsub(p, eye);
    float z = vdot(d, f);
    if (z < near_ * 1.01f || z < 0.05f) return false;
    float x = vdot(d, s), y = vdot(d, u);
    float nx = x / (z * tanh_ * aspect), ny = y / (z * tanh_);
    if (mirror_x) nx = -nx;
    out->x = (nx * .5f + .5f) * W;
    out->y = (.5f - ny * .5f) * H;
    return true;
}
static uint32_t rgba(int r, int g, int b, int a) { return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24); }

static void draw_poly(struct ImDrawList *dl, const Vec3 *pts, int n, Vec3 eye, Vec3 s, Vec3 u, Vec3 f, float th, float asp, float nr, float W, float H, float fade)
{
    ImVec2 prev = {0, 0};
    bool have = false;
    const int a_glow2 = (int)(40 * fade), a_glow = (int)(110 * fade), a_core = (int)(255 * fade);
    for (int i = 0; i < n; ++i) {
        ImVec2 q;
        bool ok = project(pts[i], eye, s, u, f, th, asp, nr, W, H, &q);
        if (ok && have) {
            ImDrawList_AddLine(dl, prev, q, rgba(255, 190, 40, a_glow2), 11.f * intensity);
            ImDrawList_AddLine(dl, prev, q, rgba(255, 215, 60, a_glow), 5.f * intensity);
            ImDrawList_AddLine(dl, prev, q, rgba(255, 252, 225, a_core), 1.8f * intensity);
        }
        prev = q;
        have = ok;
    }
}

static void render_bolts(float W, float H)
{
    if (!camera_ptr || bolt_time <= 0.f) return;
    Vec3 eye = vec_at(camera_ptr + CAMERA_EYE), target = vec_at(camera_ptr + CAMERA_TARGET), upv = vec_at(camera_ptr + CAMERA_UP);
    float fov = real(camera_ptr + CAMERA_FOV), asp = real(camera_ptr + CAMERA_ASPECT), nr = real(camera_ptr + CAMERA_NEAR);
    if (fov > 3.2f) fov *= 0.01745329f;          // derajat -> radian bila perlu
    if (!(fov > .05f && fov < 3.f) || !(asp > .5f)) return;
    Vec3 f = vnorm(vsub(target, eye)), s = vnorm(vcross(f, upv)), u = vcross(s, f);
    float th = tanf_(fov * .5f);
    float fade = bolt_time > .12f ? 1.f : bolt_time / .12f;
    struct ImDrawList *dl = igGetBackgroundDrawList_Nil();
    if (!dl) return;
    for (int k = 0; k < MAX_BOLTS; ++k) {
        draw_poly(dl, bolt[k], SEGS + 1, eye, s, u, f, th, asp, nr, W, H, fade);
        draw_poly(dl, branch[k], 4, eye, s, u, f, th, asp, nr, W, H, fade * .8f);
    }
    // percikan di sekitar pemain
    ImVec2 c;
    if (project(vadd(g_origin, (Vec3){0, 1.1f * g_unit, 0}), eye, s, u, f, th, asp, nr, W, H, &c) && bolt_time > .05f) {
        ImDrawList_AddCircleFilled(dl, c, 40.f * intensity * fade, rgba(255, 200, 40, (int)(26 * fade)), 20);
        for (int i = 0; i < 10; ++i) {
            ImVec2 p = {c.x + rr(-150, 150), c.y + rr(-110, 110)};
            ImDrawList_AddCircleFilled(dl, p, rr(1.2f, 3.f), rgba(255, 245, 190, (int)(220 * fade)), 6);
        }
    }
}

static void trigger(uintptr_t player)
{
    Vec3 q = vec_at(player + ACTOR_ORIENTATION);
    float w = real(player + ACTOR_ORIENTATION + 12);
    float sn = 2.f * (q.x * q.z + w * q.y), cs = 1.f - 2.f * (q.x * q.x + q.y * q.y);
    g_fwd = vnorm((Vec3){sn, 0, cs});
    g_right = (Vec3){g_fwd.z, 0, -g_fwd.x};
    g_origin = vec_at(player + ACTOR_POSITION);
    if (camera_ptr) {
        Vec3 d = vsub(vec_at(camera_ptr + CAMERA_EYE), g_origin);
        float dist = sqrtf_(vdot(d, d));
        g_unit = dist > 0.5f ? dist / 4.5f : 1.f;
        if (g_unit < .2f) g_unit = .2f;
    }
    ++trigger_count;
    bolt_time = .42f;
    since_regen = 0;
    regenerate();
}

void forge_onLoad(ForgeInfo *info)
{
    const char name[] = "Zenitsu Thunder LS";
    // Layout ini cocok dengan Forge PluginInitParams: ForgeVersion + char name[64].
    info->major = 2; info->minor = 0; info->patch = 0;
    for (unsigned i = 0; i < sizeof name; ++i) info->name[i] = name[i];
}

// Forge v2 plugin lifecycle: onLoad mengisi metadata, lalu onInit dipanggil
// setelah logger siap. Sediakan simbol ini agar sesuai dengan entry ABI terbaru.
void forge_onInit(void)
{
    attempted = false;
    compatible = false;
    reason = 0;
    camera_ptr = 0;
    update_count = trigger_count = draw_count = 0;
    last_player = 0;
    bolt_time = 0.f;
    forge_log(3, "[ZenitsuLS] initialized; waiting for MHGU frame checks");
}

#ifndef HOSTTEST
void forge_onUpdate(float dt)
{
    ++update_count;
    if (!attempted) setup();
    if (!compatible || !enabled) return;
    if (bolt_time > 0.f) {
        bolt_time -= dt;
        since_regen += dt;
        if (since_regen > .05f && bolt_time > 0.f) { since_regen = 0; regenerate(); }
    }
    uintptr_t player = local_player();
    last_player = player;
    if (!player) return;
    if (forge_input_isPressed(BTN_X) || forge_input_isPressed(BTN_A) || (use_y && forge_input_isPressed(BTN_Y))) trigger(player);
}

void forge_onImGuiFreeRender(void)
{
    if (!compatible || !enabled || bolt_time <= 0.f) return;
    const float *vp = igGetMainViewport();           // ImGuiViewport: ID, Flags, Pos(8), Size(16)
    float W = vp ? vp[4] : 1280.f, H = vp ? vp[5] : 720.f;
    if (!(W > 100.f && W < 8000.f && H > 100.f && H < 8000.f)) { W = 1280.f; H = 720.f; }
    ++draw_count;
    render_bolts(W, H);
}

static void u2s(char *dst, unsigned v) { char t[12]; int n = 0; if (!v) t[n++] = '0'; while (v) { t[n++] = '0' + v % 10; v /= 10; } for (int i = 0; i < n; ++i) dst[i] = t[n - 1 - i]; dst[n] = 0; }
static void line(const char *label, unsigned v)
{
    char buf[80]; int n = 0;
    for (const char *p = label; *p && n < 60; ++p) buf[n++] = *p;
    u2s(buf + n, v); igTextUnformatted(buf, 0);
}
void forge_onImGuiRender(void)
{
    if (!igCollapsingHeader_TreeNodeFlags("Zenitsu Thunder (LS)##ZenitsuLS", 0)) return;
    static const char *const why[] = {
        "STATUS: belum dijalankan (onUpdate belum dipanggil)",
        "STATUS: GAGAL - alamat teks game tidak terbaca",
        "STATUS: GAGAL - kode GET_LOCAL_PLAYER tidak cocok (build game beda)",
        "STATUS: GAGAL - kode kamera VIEW tidak cocok (build game beda)",
        "STATUS: GAGAL - kode kamera PROJECTION tidak cocok (build game beda)",
        "STATUS: GAGAL - hook tidak terpasang",
        "STATUS: SIAP" };
    igTextUnformatted(why[reason], 0);
    line("onUpdate dipanggil: ", update_count);
    line("kamera tertangkap: ", camera_ptr ? 1 : 0);
    line("pemain ditemukan: ", last_player ? 1 : 0);
    line("petir dipicu: ", trigger_count);
    line("frame digambar: ", draw_count);
    igCheckbox("Aktif", &enabled);
    igCheckbox("Cermin kiri-kanan (jika petir terbalik)", &mirror_x);
    igCheckbox("Juga picu dengan tombol Y", &use_y);
    igSliderFloat("Terang/tebal", &intensity, 0.3f, 2.5f, "%.2f", 0);
    igSliderFloat("Panjang", &length_scale, 0.4f, 2.5f, "%.2f", 0);
    if (igButton("Tes petir", (ImVec2){0, 0})) { uintptr_t p = local_player(); if (p && compatible) trigger(p); }
}
#endif
