#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "Level.h"
#include "Camera.h"
#include "Shader.h"

#include <iostream>
#include <string>
#include <chrono>
#include <algorithm>
#include <random>
#include <cstdio>
#include <cstring>
#include <vector>
#include <windows.h>

// ---- 5x7 bitmap font + CPU glyph atlas for the on-screen stats HUD ----
struct HudGlyph { char c; unsigned char rows[7]; };
static const HudGlyph HUD_FONT[] = {
    {' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
    {'-', {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},
    {'.', {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
    {':', {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}},
    {'0', {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
    {'1', {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
    {'2', {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}},
    {'3', {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}},
    {'4', {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
    {'5', {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
    {'6', {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}},
    {'7', {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
    {'8', {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
    {'9', {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
    {'F', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
    {'P', {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
    {'S', {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
    {'X', {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
    {'Y', {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
    {'Z', {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
    {'A', {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'C', {0x0F,0x10,0x10,0x10,0x10,0x10,0x0F}},
    {'E', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
    {'L', {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
    {'M', {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
    {'=', {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}},
};
static const unsigned char* hudGlyph(char c)
{
    for (const HudGlyph& g : HUD_FONT) if (g.c == c) return g.rows;
    return HUD_FONT[0].rows; // unknown -> blank
}

static const int HUD_TEX_W = 768;
static const int HUD_TEX_H = 64;
// Rasterize two text lines into an RGBA atlas (white coverage in all channels).
static void buildHudAtlas(const char* line1, const char* line2, unsigned char* out)
{
    std::memset(out, 0, HUD_TEX_W * HUD_TEX_H * 4);
    const int S = 3;         // pixel scale per font dot (bigger, crisper glyphs)
    const int ADV = 6 * S;   // 5 cols + 1 gap, scaled
    auto put = [&](int x, int yTop, unsigned char v) {
        if (x < 0 || x >= HUD_TEX_W || yTop < 0 || yTop >= HUD_TEX_H) return;
        int y = HUD_TEX_H - 1 - yTop; // flip: GL texture origin is bottom-left
        unsigned char* p = out + (y * HUD_TEX_W + x) * 4;
        p[0] = p[1] = p[2] = p[3] = v;
    };
    auto drawLine = [&](const char* s, int yBase) {
        int cx = 4;
        for (const char* p = s; *p; ++p) {
            const unsigned char* g = hudGlyph(*p);
            for (int r = 0; r < 7; ++r)
                for (int col = 0; col < 5; ++col)
                    if (g[r] & (1u << (4 - col)))
                        for (int sy = 0; sy < S; ++sy)
                            for (int sx = 0; sx < S; ++sx)
                                put(cx + col * S + sx, yBase + r * S + sy, 255);
            cx += ADV;
        }
    };
    drawLine(line1, 6);
    drawLine(line2, 6 + 7 * S + 8);
}

// Resolve shaders/ relative to the executable directory.
static std::string exeShaderPath(const char* file)
{
    char buf[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf);
    size_t slash = p.find_last_of("\\/");
    std::string dir = (slash == std::string::npos) ? "." : p.substr(0, slash);
    return dir + "\\shaders\\" + file;
}

// Save current framebuffer to a 24-bit BMP file (no external image lib).
static void saveBMP(const char* path, int w, int h)
{
    std::vector<unsigned char> pixels(w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    FILE* f = nullptr;
    fopen_s(&f, path, "wb");
    if (!f) return;
    int rowSize = ((w * 3 + 3) / 4) * 4;
    unsigned int imgSize = rowSize * h;
    unsigned char header[54] = {0};
    header[0] = 'B'; header[1] = 'M';
    unsigned int fileSize = 54 + imgSize;
    memcpy(header + 2, &fileSize, 4);
    header[10] = 54;
    unsigned int dib = 40;
    memcpy(header + 14, &dib, 4);
    memcpy(header + 18, &w, 4);
    int hNeg = -h;
    memcpy(header + 22, &hNeg, 4);
    header[26] = 1; header[28] = 24;
    memcpy(header + 34, &imgSize, 4);
    fwrite(header, 1, 54, f);
    std::vector<unsigned char> row(rowSize, 0);
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            unsigned char* src = &pixels[((h - 1 - y) * w + x) * 4];
            row[x * 3 + 0] = src[2];
            row[x * 3 + 1] = src[1];
            row[x * 3 + 2] = src[0];
        }
        fwrite(row.data(), 1, rowSize, f);
    }
    fclose(f);
}

    // (comment)
static Camera camera(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), -90.0f, 0.0f);
static float lastFrame = 0.0f;
static bool keys[1024] = { false };
// Map view has three states: 0 = hidden, 1 = corner minimap, 2 = centered full map.
static int minimapState = 1;
static bool isSprinting = false;

// Jump state: SPACE applies an upward impulse, gravity pulls the player back
// down, and Level::collide() provides the ground/ceiling clamp on landing.
static bool jumpQueued = false;
static bool onGround = true;
static float verticalVel = 0.0f;
static bool spacePrev = false;   // for physical SPACE edge detection

// Anti-stuck watchdog: if the player asks to move but the resolved position
// barely changes for a sustained period, they are wedged in a wall corner.
// After the timeout we rescue them to the nearest open tile centre.
static float stuckTimer = 0.0f;
static float noProgressTimer = 0.0f;
static glm::vec3 prevResolvedPos = glm::vec3(0.0f);
static bool hasPrevResolved = false;
static bool gWantMove = false;   // set from LIVE key state each frame

// Read the PHYSICAL key state from Windows. glfwGetKey() only reflects the
// last key event GLFW saw; if a key was pressed while the window was unfocused
// (Alt+Tab, another popup), GLFW never sees the press and reports "released"
// forever until the key is released and pressed again. GetAsyncKeyState has no
// such focus dependency, so movement is immune to focus changes.
static bool keyDownWin(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// Diagnostic log: appended with one line every ~0.5 s while playing. If the
// player ever freezes, the last lines reveal position / keys / clamp state.
static float diagTimer = 0.0f;
static void writeDiag(float t, const Level& level, bool smoke, GLFWwindow* window)
{
    if (smoke) return;
    diagTimer += 1.0f / 60.0f;
    if (diagTimer < 0.5f) return;
    diagTimer = 0.0f;
    FILE* f = nullptr;
    if (fopen_s(&f, "diagnostic.txt", "a") == 0 && f)
    {
        int cx = (int)std::floor((camera.Position.x - level.originX) / Level::CELL);
        int cz = (int)std::floor((camera.Position.z - level.originZ) / Level::CELL);
        bool inWall = cx < 0 || cx >= Level::GRID_X || cz < 0 || cz >= Level::GRID_Z
                      ? true : !level.isCorridor(camera.Position.x, camera.Position.z);
        bool physW = keyDownWin('W'), physA = keyDownWin('A'),
             physS = keyDownWin('S'), physD = keyDownWin('D');
        fprintf(f, "t=%7.1f pos=(%7.2f,%6.2f,%7.2f) cell=(%d,%d) inWall=%d "
                   "wantMove=%d phys=%d%d%d%d stuck=%.2f np=%.2f vVel=%6.2f onGround=%d "
                   "yaw=%6.1f pitch=%5.1f focus=%d\n",
                t, camera.Position.x, camera.Position.y, camera.Position.z, cx, cz,
                inWall ? 1 : 0, gWantMove ? 1 : 0,
                physW?1:0, physA?1:0, physS?1:0, physD?1:0,
                stuckTimer, noProgressTimer, verticalVel, onGround ? 1 : 0,
                camera.Yaw, camera.Pitch,
                glfwGetWindowAttrib(window, GLFW_FOCUSED) ? 1 : 0);
        fclose(f);
    }
}

static const float WALK_SPEED = 3.2f;
static const float RUN_SPEED = 8.0f;
static const float WALK_FOV = 45.0f;
static const float RUN_FOV = 55.0f;
static const float JUMP_SPEED = 5.4f;   // initial upward velocity (m/s)
static const float GRAVITY = 17.0f;     // downward acceleration (m/s^2)


static int lastMouseX = 0, lastMouseY = 0;
static bool firstMouse = true;
static bool mouseCaptured = true;
static int savedWinX = 100, savedWinY = 100;
static int savedWinW = 1280, savedWinH = 720;

static void setMouseCapture(GLFWwindow* window, bool capture)
{
    mouseCaptured = capture;
    glfwSetInputMode(window, GLFW_CURSOR,
                     capture ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    firstMouse = true;
}

static void toggleFullscreen(GLFWwindow* window)
{
    GLFWmonitor* mon = glfwGetWindowMonitor(window);
    if (mon)
    {
        glfwSetWindowMonitor(window, nullptr, savedWinX, savedWinY,
                             savedWinW, savedWinH, 0);
    }
    else
    {
        glfwGetWindowPos(window, &savedWinX, &savedWinY);
        glfwGetWindowSize(window, &savedWinW, &savedWinH);
        GLFWmonitor* primary = glfwGetPrimaryMonitor();
        const GLFWvidmode* mode = primary ? glfwGetVideoMode(primary) : nullptr;
        if (mode)
            glfwSetWindowMonitor(window, primary, 0, 0,
                                 mode->width, mode->height, mode->refreshRate);
    }
    firstMouse = true;
}

static void key_callback(GLFWwindow* window, int key, int scancode, int action, int mode)
{
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
    {
        // First ESC releases the cursor, second ESC quits.
        if (mouseCaptured) setMouseCapture(window, false);
        else glfwSetWindowShouldClose(window, true);
        return;
    }
    if (key == GLFW_KEY_F11 && action == GLFW_PRESS)
        toggleFullscreen(window);
    // Queue a jump only on the press edge (keys[] still holds the old value),
    // so holding SPACE does not auto-bunny-hop.
    if (key == GLFW_KEY_SPACE && action == GLFW_PRESS && !keys[GLFW_KEY_SPACE])
        jumpQueued = true;
    if (key >= 0 && key < 1024)
    {
        if (action == GLFW_PRESS) keys[key] = true;
        else if (action == GLFW_RELEASE) keys[key] = false;
    }
    if (key == GLFW_KEY_M && action == GLFW_PRESS)
        minimapState = (minimapState + 1) % 3;   // corner -> centered full map -> off -> corner
}

static void mouse_callback(GLFWwindow* window, double xpos, double ypos)
{
    if (!mouseCaptured) return;
    if (firstMouse)
    {
        lastMouseX = (int)xpos;
        lastMouseY = (int)ypos;
        firstMouse = false;
    }
    float dx = (float)(xpos - lastMouseX);
    float dy = (float)(ypos - lastMouseY);
    lastMouseX = (int)xpos;
    lastMouseY = (int)ypos;
    // Screen Y grows downward; camera pitch grows upward.
    camera.ProcessMouseMovement(dx, -dy);
}

static void mouse_button_callback(GLFWwindow* window, int button, int action, int mods)
{
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && !mouseCaptured)
        setMouseCapture(window, true);
}

static void window_focus_callback(GLFWwindow* window, int focused)
{
    if (focused) firstMouse = true;
}

static void framebuffer_size_callback(GLFWwindow* window, int width, int height)
{
    glViewport(0, 0, width > 0 ? width : 1, height > 0 ? height : 1);
}

static void processInput(GLFWwindow* window, float dt)
{
    bool kW = keyDownWin('W'), kS = keyDownWin('S'),
         kA = keyDownWin('A'), kD = keyDownWin('D');
    gWantMove = kW || kS || kA || kD;

    // Hold either Shift to run. FOV eases wider while running for speed feedback.
    isSprinting = keyDownWin(VK_SHIFT);
    camera.MovementSpeed = isSprinting ? RUN_SPEED : WALK_SPEED;
    float targetFov = isSprinting ? RUN_FOV : WALK_FOV;
    camera.Zoom += (targetFov - camera.Zoom) * std::min(1.0f, dt * 8.0f);

    if (kW) camera.ProcessKeyboard(FORWARD, dt);
    if (kS) camera.ProcessKeyboard(BACKWARD, dt);
    if (kA) camera.ProcessKeyboard(LEFT, dt);
    if (kD) camera.ProcessKeyboard(RIGHT, dt);

    // Jump: a single impulse on SPACE press, then ballistic gravity. Use the
    // physical key edge so a lost GLFW focus cannot swallow the keypress.
    bool spaceNow = keyDownWin(VK_SPACE);
    if (spaceNow && !spacePrev && onGround)
    {
        verticalVel = JUMP_SPEED;
        onGround = false;
    }
    spacePrev = spaceNow;
    jumpQueued = false;
    // Gravity always acts. Standing on ground is handled by collide()'s clamp
    // plus updateGroundState(); walking off a ledge therefore falls naturally.
    verticalVel -= GRAVITY * dt;
    camera.Position.y += verticalVel * dt;
}

// Teleport the player to the centre of the nearest open tile (spiral search).
// Used only by the anti-stuck watchdog, never during normal movement.
static void rescueToNearestOpen(Level& level)
{
    int cx = (int)std::floor((camera.Position.x - level.originX) / Level::CELL);
    int cz = (int)std::floor((camera.Position.z - level.originZ) / Level::CELL);
    cx = std::max(0, std::min(Level::GRID_X - 1, cx));
    cz = std::max(0, std::min(Level::GRID_Z - 1, cz));
    int bx = cx, bz = cz;
    bool found = false;
    for (int r = 0; r < 12 && !found; ++r)
        for (int dz = -r; dz <= r && !found; ++dz)
            for (int dx = -r; dx <= r && !found; ++dx)
            {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                int nx = cx + dx, nz = cz + dz;
                if (nx < 0 || nx >= Level::GRID_X || nz < 0 || nz >= Level::GRID_Z) continue;
                float wx = level.originX + (nx + 0.5f) * Level::CELL;
                float wz = level.originZ + (nz + 0.5f) * Level::CELL;
                if (level.isCorridor(wx, wz))
                {
                    bx = nx; bz = nz; found = true;   // break all three loops
                }
            }
    camera.Position.x = level.originX + (bx + 0.5f) * Level::CELL;
    camera.Position.z = level.originZ + (bz + 0.5f) * Level::CELL;
    camera.Position.y = level.floorAt(camera.Position.x, camera.Position.z) + Level::EYE;
    verticalVel = 0.0f;
    onGround = true;
    stuckTimer = 0.0f;
    noProgressTimer = 0.0f;
    hasPrevResolved = false;
}

// Called right after Level::collide() so the grounded flag matches the
// clamped final position (walking on flat ground, ramps, or landing).
// Also runs the anti-stuck watchdog: a sustained no-progress while moving
// means the player is wedged and gets rescued to a safe tile centre.
static void updateGroundState(Level& level, bool wantsToMove, float dt)
{
    float groundY = level.floorAt(camera.Position.x, camera.Position.z) + Level::EYE;
    // collide() has already clamped y to at least groundY, so reaching it
    // means the player is standing (or has just landed).
    if (camera.Position.y <= groundY + 1e-3f)
    {
        camera.Position.y = groundY;
        verticalVel = 0.0f;
        onGround = true;
    }

    // --- anti-stuck watchdog (horizontal plane only) ---
    // ONLY trigger a rescue when the camera centre is genuinely embedded in
    // solid geometry. Pushing into a wall while holding W is normal maze
    // navigation and must NEVER teleport the player -- doing so visibly
    // "phases through walls" and was the cause of the reported bug.
    bool inWall = !level.isCorridor(camera.Position.x, camera.Position.z);
    if (inWall)
    {
        stuckTimer += dt;
        if (stuckTimer > 1.0f) { rescueToNearestOpen(level); stuckTimer = 0.0f; }
    }
    else
    {
        stuckTimer = 0.0f;
    }
    // Track "pressing forward but not moving" purely for diagnostics; the
    // collision resolver already prevents true interpenetration, so no teleport.
    float moved = hasPrevResolved
                ? std::hypot(camera.Position.x - prevResolvedPos.x,
                             camera.Position.z - prevResolvedPos.z) : 1.0f;
    bool noProgress = wantsToMove && moved < 0.01f;
    noProgressTimer = noProgress ? noProgressTimer + dt : 0.0f;
    prevResolvedPos = camera.Position;
    hasPrevResolved = true;
}

static std::string shaderDir()
{
    // (comment)
    return "shaders";
}

int main(int argc, char** argv)
{
    // arguments: [seed] [--smoke] [outdir]
    // No seed => fresh random layout on every startup (requirement 3.2.1).
    // Optional numeric seed => reproducible layout for debugging/screenshots.
    bool smokeMode = false;
    std::string smokeDir = "screenshots";
    uint32_t seed = std::random_device{}();
    int argi = 1;
    if (argc > argi && std::string(argv[argi]) != "--smoke")
    { try { seed = (uint32_t)std::stoul(argv[argi]); } catch (...) {} ++argi; }
    if (argc > argi && std::string(argv[argi]) == "--smoke") { smokeMode = true; ++argi; }
    if (argc > argi) { smokeDir = argv[argi]; ++argi; }
    bool hidden = smokeMode;

    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (hidden) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

    const int W = 1280, H = 720;
    GLFWwindow* window = glfwCreateWindow(W, H, "Backrooms - Loading...", nullptr, nullptr);
    if (!window) { std::cerr << "Failed to create window" << std::endl; glfwTerminate(); return -1; }
    glfwMakeContextCurrent(window);
    glfwSetKeyCallback(window, key_callback);
    glfwSetCursorPosCallback(window, mouse_callback);
    glfwSetMouseButtonCallback(window, mouse_button_callback);
    glfwSetWindowFocusCallback(window, window_focus_callback);
    glfwSetFramebufferSizeCallback(window, framebuffer_size_callback);
    setMouseCapture(window, true);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    { std::cerr << "Failed to init GLAD" << std::endl; return -1; }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    Shader shader(exeShaderPath("scene.vert").c_str(), exeShaderPath("scene.frag").c_str());
    Shader markerShader(exeShaderPath("marker.vert").c_str(), exeShaderPath("marker.frag").c_str());
    Shader hudShader(exeShaderPath("hud.vert").c_str(), exeShaderPath("hud.frag").c_str());

    // Screen-space stats HUD: one dynamic RGBA glyph-atlas texture + a quad.
    unsigned int hudTex = 0;
    glGenTextures(1, &hudTex);
    glBindTexture(GL_TEXTURE_2D, hudTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, HUD_TEX_W, HUD_TEX_H, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    unsigned int hudVao = 0, hudVbo = 0;
    glGenVertexArrays(1, &hudVao);
    glGenBuffers(1, &hudVbo);
    glBindVertexArray(hudVao);
    glBindBuffer(GL_ARRAY_BUFFER, hudVbo);
    // pos.xy (NDC) + uv.xy, interleaved; 4 verts, updated each frame.
    glBufferData(GL_ARRAY_BUFFER, 4 * 4 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    std::vector<unsigned char> hudPixels((size_t)HUD_TEX_W * HUD_TEX_H * 4, 0);
    float hudRefreshTimer = 1.0f; // force first update on frame 1

    Level level;
    level.generate(seed);
    std::cout << "Seed: " << seed << "  Verts: " << level.vertices.size() / 10
              << "  Lights: " << level.lights.size() << std::endl;
    std::cout << "Layout: open=" << level.statOpenCells
              << " corridors=" << level.statCorridors
              << " turns=" << level.statTurns
              << " branches=" << level.statBranches
              << " connected=" << (level.statConnected ? "YES" : "NO")
              << " height=[" << level.statMinH << "," << level.statMaxH << "]"
              << " flat=" << level.statFlatCells
              << " steep=" << level.statSteepCells << std::endl;

    // ---------- VAO/VBO ----------
    unsigned int VAO, VBO;
    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);
    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER,
                 level.vertices.size() * sizeof(float), level.vertices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 10 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 10 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 10 * sizeof(float), (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, 10 * sizeof(float), (void*)(8 * sizeof(float)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, 10 * sizeof(float), (void*)(9 * sizeof(float)));
    glEnableVertexAttribArray(4);
    glBindVertexArray(0);

    // (comment)
    glm::vec3 lightColArr[16];
    for (int i = 0; i < 16; ++i) lightColArr[i] = glm::vec3(1.0f, 0.90f, 0.68f) * 0.55f;

    // (comment)
    float fpsTimer = 0.0f, frameCount = 0.0f, displayFPS = 60.0f; // start at a sane value; real FPS after first 0.5s window
    float titleTimer = 0.0f;
    auto startTime = std::chrono::steady_clock::now();

    // smoke mode: capture frames at several viewpoints then exit
    int smokeFrames = 0;
    const int smokeTotal = 8;
    const int framesPerShot = 20;
    std::vector<glm::vec3> vantagePos;
    std::vector<float> vantageYaw;
    // Pick open-area vantage points for smoke screenshots only.
    // Gameplay spawn is fixed at the hall center below.
    {
        struct V { glm::vec3 p; float yaw; float score; };
        static const float dirs[4] = { -90.0f, 0.0f, 90.0f, 180.0f };
        std::vector<V> all;
        for (int cz = 2; cz < Level::GRID_Z - 2; ++cz)
            for (int cx = 2; cx < Level::GRID_X - 2; ++cx)
            {
                glm::vec3 p(level.originX + (cx + 0.5f) * Level::CELL, 0,
                            level.originZ + (cz + 0.5f) * Level::CELL);
                int open = level.openCountAt(p.x, p.z);
                if (open < 2) continue;
                float bestClear = 0.0f, bestYaw = -90.0f;
                for (float y : dirs)
                {
                    float clear = level.clearDepthAlongYaw(p.x, p.z, y);
                    if (clear > bestClear) { bestClear = clear; bestYaw = y; }
                }
                if (bestClear < Level::CELL * 2.0f) continue;
                // Stand on flat ground; look toward a slope a few cells away so
                // the ramp appears in frame without the camera being inside it.
                const float d = 0.20f;
                float hx = (level.floorAt(p.x + d, p.z) - level.floorAt(p.x - d, p.z)) / (2 * d);
                float hz = (level.floorAt(p.x, p.z + d) - level.floorAt(p.x, p.z - d)) / (2 * d);
                if (std::sqrt(hx * hx + hz * hz) > 0.9f) continue;
                float hHere = level.floorAt(p.x, p.z);
                float rLook = Level::CELL * 3.0f;
                float yawRad = bestYaw * 3.14159265f / 180.0f;
                float hAhead = level.floorAt(p.x + std::cos(yawRad) * rLook,
                                             p.z + std::sin(yawRad) * rLook);
                float slope = std::fabs(hAhead - hHere);
                all.push_back({ p, bestYaw, bestClear + open * 2.0f + slope * 22.0f });
            }
        std::sort(all.begin(), all.end(), [](const V& a, const V& b) { return a.score > b.score; });
        for (size_t i = 0; i < all.size(); ++i)
        {
            bool isFar = true;
            for (size_t j = 0; j < vantagePos.size(); ++j)
                if (glm::distance(all[i].p, vantagePos[j]) < Level::CELL * 6.0f) { isFar = false; break; }
            if (isFar && vantagePos.size() < (size_t)smokeTotal)
            { vantagePos.push_back(all[i].p); vantageYaw.push_back(all[i].yaw); }
        }
    }

    // Fixed spawn: the exact center cell of the maze (world origin for odd GRID).
    // Level::forceCenterHub() guarantees four open corridors from this cell.
    const float centerX = level.originX + (Level::GRID_X * 0.5f) * Level::CELL;
    const float centerZ = level.originZ + (Level::GRID_Z * 0.5f) * Level::CELL;
    camera.Position = glm::vec3(centerX,
                                level.floorAt(centerX, centerZ) + Level::EYE,
                                centerZ);
    camera.Yaw = level.bestOpenYaw(centerX, centerZ);
    camera.Pitch = 0.0f;
    // Rebuild camera vectors after directly assigning Yaw/Pitch.
    camera.ProcessMouseMovement(0.0f, 0.0f, false);
    std::cout << "Center open=" << level.openCountAt(centerX, centerZ)
              << " spawnYaw=" << camera.Yaw << std::endl;

    // Smoke screenshots must include the real startup view first.
    if (smokeMode)
    {
        vantagePos.insert(vantagePos.begin(), camera.Position);
        vantageYaw.insert(vantageYaw.begin(), camera.Yaw);
        if (vantagePos.size() > (size_t)smokeTotal) vantagePos.resize(smokeTotal);
        vantageYaw.resize(vantagePos.size());
    }

    // Auto-calibrate spawn yaw by actually rendering candidate directions.
    // A lit corridor shows strong depth/luminance variation; a bare wall is uniform.
    {
        // Only axis-aligned corridor directions are candidates.
        static const float testYaws[4] = { -90.0f, 0.0f, 90.0f, 180.0f };
        float bestYaw = camera.Yaw, bestScore = -1.0f;
        glm::vec3 spawnPos = camera.Position;
        // Geometry first: pick the direction with the longest unobstructed
        // sight line. A textured wall close by can have high pixel variance
        // but must never be chosen as the spawn view.
        float bestClear = -1.0f;
        for (float ty : testYaws)
        {
            float clear = level.clearDepthAlongYaw(spawnPos.x, spawnPos.z, ty);
            if (clear > bestClear) { bestClear = clear; bestYaw = ty; }
        }
        shader.use();
        shader.setInt("lightCount", 8);
        shader.setFloat("minimapMode", 0.0f);
        shader.setFloat("fogDensity", 0.025f);
        shader.setFloat("time", 0.0f);
        shader.setFloat("fearLevel", 0.5f);
        // nearest lights to spawn
        std::vector<int> nl;
        for (size_t i = 0; i < level.lights.size(); ++i) nl.push_back((int)i);
        std::partial_sort(nl.begin(), nl.begin() + (nl.size() < 8 ? nl.size() : 8), nl.end(),
            [&](int a, int b) { return glm::distance(level.lights[a], spawnPos) < glm::distance(level.lights[b], spawnPos); });
        int lc = (int)(nl.size() < 8 ? nl.size() : 8);
        shader.setInt("lightCount", lc);
        for (int i = 0; i < lc; ++i)
        {
            shader.setVec3("lightPos[" + std::to_string(i) + "]", level.lights[nl[i]]);
            shader.setVec3("lightColor[" + std::to_string(i) + "]", glm::vec3(1.0f, 0.9f, 0.68f) * 0.55f);
        }
        shader.setMat4("model", glm::mat4(1.0f));
        shader.setVec3("camPos", spawnPos);
        int calW = W, calH = H;
        glfwGetFramebufferSize(window, &calW, &calH);
        if (calW < 1) calW = 1;
        if (calH < 1) calH = 1;
        glViewport(0, 0, calW, calH);
        glm::mat4 calProj = glm::perspective(glm::radians(camera.Zoom),
                                             (float)calW / calH, 0.1f, 60.0f);
        shader.setMat4("projection", calProj);
        for (float ty : testYaws)
        {
            float r = glm::radians(ty);
            glm::vec3 front(cos(r), 0.0f, sin(r));
            glm::mat4 calView = glm::lookAt(spawnPos, spawnPos + front, glm::vec3(0, 1, 0));
            shader.setMat4("view", calView);
            glClearColor(0.045f, 0.042f, 0.028f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glBindVertexArray(VAO);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(level.vertices.size() / 10));
            // Read a downsampled center region and score luminance variance.
            const int SW = 64, SH = 36;
            std::vector<unsigned char> px(SW * SH * 4);
            // Resample full frame to a small grid for scoring.
            {
                std::vector<unsigned char> full(calW * calH * 4);
                glReadPixels(0, 0, calW, calH, GL_RGBA, GL_UNSIGNED_BYTE, full.data());
                for (int sy = 0; sy < SH; ++sy)
                    for (int sx = 0; sx < SW; ++sx)
                    {
                        int fx = sx * calW / SW, fy = sy * calH / SH;
                        int di = (sy * SW + sx) * 4, si = (fy * calW + fx) * 4;
                        px[di] = full[si]; px[di+1] = full[si+1];
                        px[di+2] = full[si+2]; px[di+3] = full[si+3];
                    }
            }
            double sum = 0, sum2 = 0; int n = SW * SH;
            for (int i = 0; i < n; ++i)
            {
                double lum = 0.299 * px[i*4] + 0.587 * px[i*4+1] + 0.114 * px[i*4+2];
                sum += lum; sum2 += lum * lum;
            }
            double mean = sum / n;
            double variance = sum2 / n - mean * mean;
            // A corridor view shows dark floor/ceiling with a bright distant lamp,
            // so its mean is moderate and variance is high. A close-up wall is
            // bright and uniform. Reward variance but penalize high mean.
            double score = level.clearDepthAlongYaw(spawnPos.x, spawnPos.z, ty) * 1000.0
                         + variance;
            if (score > bestScore) { bestScore = score; bestYaw = ty; }
        }
        camera.Yaw = bestYaw;
        camera.ProcessMouseMovement(0.0f, 0.0f, false);
        if (smokeMode && !vantageYaw.empty()) vantageYaw[0] = camera.Yaw;
        std::cout << "CALIB yaw=" << bestYaw << " score=" << (int)bestScore << std::endl;
    }


    while (!glfwWindowShouldClose(window))
    {
        float now = (float)glfwGetTime();
        float dt = now - lastFrame;
        lastFrame = now;
        // Clamp long frames (alt-tab etc.) so sprint never tunnels through a wall.
        if (dt > 0.05f) dt = 0.05f;
        float elapsed = now;

        // Always use the CURRENT framebuffer size. Constants would break
        // resizing, maximizing and F11 fullscreen.
        int fbW = W, fbH = H;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        if (fbW < 1) fbW = 1;
        if (fbH < 1) fbH = 1;

        if (smokeMode && !vantagePos.empty())
        {
            size_t vi = (size_t)(smokeFrames / framesPerShot) % vantagePos.size();
            glm::vec3 vp = vantagePos[vi];
            camera.Position = glm::vec3(vp.x, level.floorAt(vp.x, vp.z) + Level::EYE, vp.z);
            verticalVel = 0.0f;
            onGround = true;
            jumpQueued = false;
            float targetYaw = vantageYaw[vi];
            // Tilt several shots down so the sloped floor is visible in frame.
            float targetPitch = ((int)vi % 2 == 0) ? -18.0f : -6.0f;
            camera.ProcessMouseMovement((targetYaw - camera.Yaw) / camera.MouseSensitivity,
                                       (targetPitch - camera.Pitch) / camera.MouseSensitivity, false);
        }

        processInput(window, dt);
        level.collide(camera.Position, 0.32f);
        updateGroundState(level, gWantMove && !smokeMode, dt);
        writeDiag(elapsed, level, smokeMode, window);

    // (comment)
        if (glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS)
            camera.ProcessMouseMovement(-60.0f * dt, 0.0f);
        if (glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS)
            camera.ProcessMouseMovement(60.0f * dt, 0.0f);
        if (glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)
            camera.ProcessMouseMovement(0.0f, 45.0f * dt);
        if (glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS)
            camera.ProcessMouseMovement(0.0f, -45.0f * dt);

    // (comment)
        frameCount++;
        fpsTimer += dt;
        if (fpsTimer >= 0.5f) { displayFPS = frameCount / fpsTimer; frameCount = 0; fpsTimer = 0.0f; }

    // (comment)
        titleTimer += dt;
        if (titleTimer >= 0.25f)
        {
            char title[240];
            const char* hint = !mouseCaptured ? " | CLICK to look again"
                             : (isSprinting ? " | RUN"
                             : (elapsed < 8.0f ? " | F11 Fullscreen | ESC Menu" : ""));
            snprintf(title, sizeof(title),
                     "Backrooms | FPS %.0f | Pos (%.2f, %.2f, %.2f) | Seed %u%s",
                     displayFPS, camera.Position.x, camera.Position.y, camera.Position.z,
                     seed, hint);
            glfwSetWindowTitle(window, title);
            titleTimer = 0.0f;
        }

    // (comment)
        float fear = 0.45f + 0.35f * (0.5f + 0.5f * sin(elapsed * 0.23f));

        glClearColor(0.045f, 0.042f, 0.028f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // (comment)
        glViewport(0, 0, fbW, fbH);
        shader.use();
        glm::mat4 model = glm::mat4(1.0f);
        glm::mat4 view = camera.GetViewMatrix();
        glm::mat4 proj = glm::perspective(glm::radians(camera.Zoom),
                                          (float)fbW / fbH, 0.1f, 60.0f);
        shader.setMat4("model", model);
        shader.setMat4("view", view);
        shader.setMat4("projection", proj);
        shader.setVec3("camPos", camera.Position);
        shader.setFloat("time", elapsed);
        shader.setFloat("fearLevel", fear);
        shader.setFloat("fogDensity", 0.020f + fear * 0.010f);
        shader.setFloat("minimapMode", 0.0f);

        
        std::vector<int> nearest;
        nearest.reserve(level.lights.size());
        for (size_t i = 0; i < level.lights.size(); ++i) nearest.push_back((int)i);
        std::partial_sort(nearest.begin(),
                          nearest.begin() + (nearest.size() < 8 ? (std::ptrdiff_t)nearest.size() : (std::ptrdiff_t)8), nearest.end(),
                          [&](int a, int b) {
                              return glm::distance(level.lights[a], camera.Position)
                                   < glm::distance(level.lights[b], camera.Position);
                          });
        int lightCount = (int)(level.lights.size() < 8 ? level.lights.size() : 8);
        shader.setInt("lightCount", lightCount);
        for (int i = 0; i < lightCount; ++i)
        {
            shader.setVec3("lightPos[" + std::to_string(i) + "]", level.lights[nearest[i]]);
            shader.setVec3("lightColor[" + std::to_string(i) + "]", lightColArr[i]);
        }
        glBindVertexArray(VAO);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(level.vertices.size() / 10));

        if (minimapState != 0)
        {
            const bool full = (minimapState == 2);   // centered full map
            int mw, mh, mx, my;
            glm::vec3 topPos;
            float spanX, spanZ;

            if (full)
            {
                // Centered square viewport covering most of the screen.
                int side = std::min(fbW, fbH) - (int)(std::min(fbW, fbH) * 0.12f);
                mw = mh = side;
                mx = (fbW - mw) / 2;
                my = (fbH - mh) / 2;
                // Camera locked to the maze centre, not the player.
                float cx = level.originX + Level::GRID_X * Level::CELL * 0.5f;
                float cz = level.originZ + Level::GRID_Z * Level::CELL * 0.5f;
                topPos = glm::vec3(cx, 30.0f, cz);
                // Separate spans keep the non-square maze undistorted inside
                // the square viewport; add a 6% margin around the whole level.
                spanX = Level::GRID_X * Level::CELL * 0.5f * 1.06f;
                spanZ = Level::GRID_Z * Level::CELL * 0.5f * 1.06f;
            }
            else
            {
                // Corner minimap: fixed square, local view around the player.
                mw = std::min(240, std::max(96, fbW / 3));
                mh = mw;
                mx = std::max(0, fbW - mw - 12);
                my = std::max(0, fbH - mh - 12);
                topPos = glm::vec3(camera.Position.x, 30.0f, camera.Position.z);
                spanX = spanZ = 16.0f;
            }

            glEnable(GL_SCISSOR_TEST);
            glScissor(mx, my, mw, mh);
            glViewport(mx, my, mw, mh);
            glClearColor(full ? 0.015f : 0.02f, full ? 0.015f : 0.02f, 0.012f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            shader.use();
            glm::mat4 topView = glm::lookAt(topPos, topPos + glm::vec3(0.0f, -1.0f, -0.001f),
                                            glm::vec3(0.0f, 0.0f, 1.0f));
            glm::mat4 topProj = glm::ortho(-spanX, spanX, -spanZ, spanZ, 0.1f, 100.0f);
            shader.setMat4("view", topView);
            shader.setMat4("projection", topProj);
            shader.setMat4("model", model);
            shader.setVec3("camPos", topPos);
            shader.setInt("lightCount", 0);
            shader.setFloat("fogDensity", 0.0f);
            shader.setFloat("minimapMode", 1.0f);
            shader.setFloat("time", elapsed);
            shader.setFloat("fearLevel", fear);
            glBindVertexArray(VAO);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(level.vertices.size() / 10));

            // Player arrow: a flat triangle drawn in world space just under the
            // top-down camera, centered on the player and rotated to match the
            // camera's horizontal facing. Depth test and culling are off so the
            // arrow is always visible on top of the map.
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            const float markerY = 20.0f;   // below camera (y=30), above the whole level
            float markerSize = full ? 2.6f : 2.0f;
            float markerVerts[] = {
                 0.0f, markerY, -markerSize,
                -0.9f * markerSize * 0.5f, markerY, 1.0f * markerSize * 0.5f,
                 0.9f * markerSize * 0.5f, markerY, 1.0f * markerSize * 0.5f,
            };
            // Camera yaw 0 faces +X while the arrow's local tip faces -Z,
            // so -(yaw + 90) maps local -Z onto the horizontal view direction.
            float arrowAngle = -(camera.Yaw + 90.0f);
            glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(arrowAngle),
                                        glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 trans = glm::translate(glm::mat4(1.0f),
                                            glm::vec3(camera.Position.x, 0.0f, camera.Position.z));
            glm::mat4 mvp = topProj * topView * trans * rot;
            markerShader.use();
            markerShader.setMat4("mvp", mvp);
            unsigned int mkVao, mkVbo;
            glGenVertexArrays(1, &mkVao); glGenBuffers(1, &mkVbo);
            glBindVertexArray(mkVao);
            glBindBuffer(GL_ARRAY_BUFFER, mkVbo);
            glBufferData(GL_ARRAY_BUFFER, sizeof(markerVerts), markerVerts, GL_DYNAMIC_DRAW);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
            glEnableVertexAttribArray(0);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glDeleteVertexArrays(1, &mkVao); glDeleteBuffers(1, &mkVbo);

            glEnable(GL_CULL_FACE);
            glEnable(GL_DEPTH_TEST);
            glDisable(GL_SCISSOR_TEST);
        }

        // ---- screen-space stats HUD (FPS + camera position), visible in fullscreen ----
        {
            // Rebuild the glyph atlas on a 0.25 s cadence (independent of title bar).
            hudRefreshTimer += dt;
            if (hudRefreshTimer >= 0.25f)
            {
                char line1[64], line2[64];
                snprintf(line1, sizeof(line1), "FPS %.0f", displayFPS);
                snprintf(line2, sizeof(line2), "X:%.2f Y:%.2f Z:%.2f",
                         camera.Position.x, camera.Position.y, camera.Position.z);
                buildHudAtlas(line1, line2, hudPixels.data());
                glBindTexture(GL_TEXTURE_2D, hudTex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, HUD_TEX_W, HUD_TEX_H,
                                GL_RGBA, GL_UNSIGNED_BYTE, hudPixels.data());
                hudRefreshTimer = 0.0f;
            }

            // The minimap block left glViewport() at its small corner rect;
            // restore the full framebuffer viewport before drawing the HUD.
            glViewport(0, 0, fbW, fbH);
            // Scale the HUD with the viewport so it grows in fullscreen and
            // shrinks again in a window. Base it on height so the aspect ratio
            // (and thus the glyph shape) stays constant across resolutions.
            float pad = fbH * 0.012f;
            float quadH = fbH * 0.105f;                       // ~10.5% of screen height
            float quadW = quadH * (float)HUD_TEX_W / (float)HUD_TEX_H;
            float x0 = (pad / (float)fbW) * 2.0f - 1.0f;
            float y1 = 1.0f - (pad / (float)fbH) * 2.0f;
            float x1 = ((pad + quadW) / (float)fbW) * 2.0f - 1.0f;
            float y0 = 1.0f - ((pad + quadH) / (float)fbH) * 2.0f;

            float q[16] = {
                x0, y0, 0.0f, 0.0f,
                x1, y0, 1.0f, 0.0f,
                x1, y1, 1.0f, 1.0f,
                x0, y1, 0.0f, 1.0f,
            };
            glBindVertexArray(hudVao);
            glBindBuffer(GL_ARRAY_BUFFER, hudVbo);
            glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(q), q);

            glDisable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            hudShader.use();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, hudTex);
            hudShader.setInt("uText", 0);
            hudShader.setVec4("uColor", 0.95f, 0.90f, 0.55f, 0.92f);
            glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
            glDisable(GL_BLEND);
            glEnable(GL_DEPTH_TEST);
            glBindVertexArray(0);
        }

        if (smokeMode)
        {
            ++smokeFrames;
            if (smokeFrames % framesPerShot == 0)
            {
                int shotIdx = smokeFrames / framesPerShot - 1;
                char name[256];
                snprintf(name, sizeof(name), "%s/shot_%02d.bmp", smokeDir.c_str(), shotIdx + 1);
                saveBMP(name, fbW, fbH);
                std::cout << "CAPTURED " << name << std::endl;
                if (shotIdx + 1 >= smokeTotal)
                    glfwSetWindowShouldClose(window, true);
            }
        }

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
