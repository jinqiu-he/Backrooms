#ifndef LEVEL_H
#define LEVEL_H

#include <glm/glm.hpp>
#include <array>
#include <vector>
#include <random>
#include <algorithm>
#include <map>
#include <cstdint>
#include <cmath>
#include <string>
#include <utility>

// Randomly generated Level 0 style maze.
// - Every generate(seed) call builds a fresh randomized DFS layout.
// - The floor uses a 5x sub-cell height field built from large flat elevation
//   plateaus (distinct altitude levels) joined by short ~60 degree ramps, so
//   climbing a ramp leads to a HIGHER flat area that continues, not a mound.
// - Geometry and collision share the exact same height function, so the player
//   can never walk through the floor, the ceiling or a wall.
// - Walls are merged solid boxes with continuous world-space UVs.
class Level
{
public:
    static constexpr uint32_t FIXED_SEED = 20261128u;
    static constexpr int GRID_X = 47;
    static constexpr int GRID_Z = 59;
    static constexpr int GRID = GRID_X;
    static constexpr float CELL = 3.3f;
    static constexpr float CEIL_H = 3.8f;
    static constexpr float WALL_H = 3.05f;
    static constexpr float EYE = 1.62f;
    static constexpr float WALL_T = 0.28f;

    // Sub-cell height field: floor detail and ramp resolution.
    static constexpr int SUB = 5;
    static constexpr int HX = GRID_X * SUB + 1;
    static constexpr int HZ = GRID_Z * SUB + 1;
    static constexpr float FLOOR_AMP = 1.7f; // max |height| of the height field

    std::vector<float> vertices;
    std::vector<glm::vec3> lights;
    std::vector<glm::vec3> floaterPositions;
    float originX, originZ;
    uint32_t seedUsed;

    int statCorridors = 0;
    int statTurns = 0;
    int statBranches = 0;
    int statOpenCells = 0;
    int statFlatCells = 0;
    int statSteepCells = 0;   // cells whose local floor gradient exceeds 45 deg
    float statMinH = 0.0f, statMaxH = 0.0f;
    bool statConnected = false;

    // Kept for compatibility: a farthest-cell "exit" marker. Arrows were
    // removed at the user's request, the exit is only a faint floor stain.
    int exitCX = 1, exitCZ = 1;
    glm::vec3 exitWorld = glm::vec3(0.0f);
    std::vector<int> exitDist;

    glm::vec3 exitPosition() const
    {
        float x = originX + (exitCX + 0.5f) * CELL;
        float z = originZ + (exitCZ + 0.5f) * CELL;
        return glm::vec3(x, floorAt(x, z), z);
    }

    bool isExitCell(int x, int z) const { return x == exitCX && z == exitCZ; }

    std::pair<int,int> exitStep(int x, int z) const
    {
        if (!valid(x, z)) return { 0, 0 };
        int cur = exitDist[z * GRID_X + x];
        if (cur <= 0) return { 0, 0 };
        static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        int best = cur, bx = 0, bz = 0;
        for (int d = 0; d < 4; ++d)
        {
            int nx = x + dx[d], nz = z + dz[d];
            if (!valid(nx, nz)) continue;
            int v = exitDist[nz * GRID_X + nx];
            if (v >= 0 && v < best) { best = v; bx = dx[d]; bz = dz[d]; }
        }
        return { bx, bz };
    }

private:
    bool solid[GRID_X][GRID_Z];
    std::vector<float> fieldH;   // fine height field, size HX*HZ
    int centerX, centerZ;

    bool valid(int x, int z) const { return x >= 0 && x < GRID_X && z >= 0 && z < GRID_Z; }
    bool isSolid(int x, int z) const { return !valid(x, z) || solid[x][z]; }
    bool isOpen(int x, int z) const { return valid(x, z) && !solid[x][z]; }

    float nodeHeight(int ix, int iz) const
    {
        ix = std::max(0, std::min(HX - 1, ix));
        iz = std::max(0, std::min(HZ - 1, iz));
        return fieldH[iz * HX + ix];
    }

public:
    Level() : originX(-GRID_X * CELL * 0.5f), originZ(-GRID_Z * CELL * 0.5f), seedUsed(0)
    {
        fieldH.assign(HX * HZ, 0.0f);
        for (int z = 0; z < GRID_Z; ++z)
            for (int x = 0; x < GRID_X; ++x) solid[x][z] = false;
        centerX = GRID_X / 2;
        centerZ = GRID_Z / 2;
    }

    void generate(uint32_t seed)
    {
        seedUsed = seed;
        std::mt19937 rng(seed);
        for (int attempt = 0; attempt < 200; ++attempt)
        {
            resetGrid();
            carveMaze(rng);
            addLoops(rng);
            openCenterHub();
            buildHeightField(rng);
            if (validateLayout()) break;
        }
        buildExitNavigation();
        buildGeometry(rng);
        placeFloaters(rng);
    }

    // Same function used by both the floor mesh and collision.
    float floorAt(float x, float z) const
    {
        float gx = (x - originX) / CELL * SUB;
        float gz = (z - originZ) / CELL * SUB;
        int ix = std::max(0, std::min(HX - 2, (int)std::floor(gx)));
        int iz = std::max(0, std::min(HZ - 2, (int)std::floor(gz)));
        float fx = std::max(0.0f, std::min(1.0f, gx - ix));
        float fz = std::max(0.0f, std::min(1.0f, gz - iz));
        float h00 = nodeHeight(ix, iz), h10 = nodeHeight(ix + 1, iz);
        float h01 = nodeHeight(ix, iz + 1), h11 = nodeHeight(ix + 1, iz + 1);
        return (h00 * (1 - fx) + h10 * fx) * (1 - fz) + (h01 * (1 - fx) + h11 * fx) * fz;
    }

    void collide(glm::vec3& pos, float radius = 0.32f) const
    {
        // Self-heal: if a position ever becomes non-finite (e.g. from a degenerate
        // movement vector), reset to the centre spawn so the player is never
        // permanently frozen. A NaN position makes every clamp below a no-op.
        if (!std::isfinite(pos.x) || !std::isfinite(pos.z) || !std::isfinite(pos.y))
        {
            pos = glm::vec3(originX + (centerX + 0.5f) * CELL,
                            floorAt(originX + (centerX + 0.5f) * CELL,
                                    originZ + (centerZ + 0.5f) * CELL) + EYE,
                            originZ + (centerZ + 0.5f) * CELL);
            return;
        }

        float minX = originX + radius + 0.02f, minZ = originZ + radius + 0.02f;
        float maxX = originX + GRID_X * CELL - radius - 0.02f;
        float maxZ = originZ + GRID_Z * CELL - radius - 0.02f;
        pos.x = std::max(minX, std::min(maxX, pos.x));
        pos.z = std::max(minZ, std::min(maxZ, pos.z));

        // More passes stop the player from oscillating in tight wall corners,
        // which could otherwise cancel movement and feel like being stuck.
        for (int pass = 0; pass < 8; ++pass)
        {
            int gx0 = std::max(0, (int)std::floor((pos.x - radius - originX) / CELL));
            int gx1 = std::min(GRID_X - 1, (int)std::floor((pos.x + radius - originX) / CELL));
            int gz0 = std::max(0, (int)std::floor((pos.z - radius - originZ) / CELL));
            int gz1 = std::min(GRID_Z - 1, (int)std::floor((pos.z + radius - originZ) / CELL));
            for (int gz = gz0; gz <= gz1; ++gz)
                for (int gx = gx0; gx <= gx1; ++gx)
                {
                    if (!solid[gx][gz]) continue;
                    float bx0 = originX + gx * CELL, bx1 = bx0 + CELL;
                    float bz0 = originZ + gz * CELL, bz1 = bz0 + CELL;
                    float nx = std::max(bx0, std::min(bx1, pos.x));
                    float nz = std::max(bz0, std::min(bz1, pos.z));
                    float dx = pos.x - nx, dz = pos.z - nz;
                    float d2 = dx * dx + dz * dz;
                    if (d2 >= radius * radius) continue;
                    if (d2 > 1e-8f)
                    {
                        float d = std::sqrt(d2);
                        pos.x += dx / d * (radius - d);
                        pos.z += dz / d * (radius - d);
                    }
                    else
                    {
                        float dl = pos.x - bx0, dr = bx1 - pos.x;
                        float df = pos.z - bz0, db = bz1 - pos.z;
                        float m = std::min(std::min(dl, dr), std::min(df, db));
                        if (m == dl) pos.x = bx0 - radius;
                        else if (m == dr) pos.x = bx1 + radius;
                        else if (m == df) pos.z = bz0 - radius;
                        else pos.z = bz1 + radius;
                    }
                }
        }
        pos.x = std::max(minX, std::min(maxX, pos.x));
        pos.z = std::max(minZ, std::min(maxZ, pos.z));

        int cgx = (int)std::floor((pos.x - originX) / CELL);
        int cgz = (int)std::floor((pos.z - originZ) / CELL);
        if (isSolid(cgx, cgz))
        {
            int bx = cgx, bz = cgz, bestR = 1 << 30;
            for (int r = 1; r < 12 && bestR == (1 << 30); ++r)
                for (int dz = -r; dz <= r && bestR == (1 << 30); ++dz)
                    for (int dx = -r; dx <= r; ++dx)
                    {
                        if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                        if (isOpen(cgx + dx, cgz + dz))
                        { bx = cgx + dx; bz = cgz + dz; bestR = r; break; }
                    }
            pos.x = originX + (bx + 0.5f) * CELL;
            pos.z = originZ + (bz + 0.5f) * CELL;
        }

        float floor = floorAt(pos.x, pos.z);
        if (pos.y < floor + EYE) pos.y = floor + EYE;
        if (pos.y > CEIL_H - 0.18f) pos.y = CEIL_H - 0.18f;
    }

    void collideGrid(glm::vec3& pos, float radius = 0.32f) const { collide(pos, radius); }

    bool isCorridor(float x, float z) const
    {
        int cx = (int)std::floor((x - originX) / CELL);
        int cz = (int)std::floor((z - originZ) / CELL);
        return valid(cx, cz) && !solid[cx][cz];
    }

    int openCountAt(float x, float z) const
    {
        int cx = (int)std::floor((x - originX) / CELL);
        int cz = (int)std::floor((z - originZ) / CELL);
        if (!valid(cx, cz)) return 0;
        return (!isSolid(cx - 1, cz)) + (!isSolid(cx + 1, cz)) +
               (!isSolid(cx, cz - 1)) + (!isSolid(cx, cz + 1));
    }

    float clearDepthAlongYaw(float x, float z, float yaw) const
    {
        float dx = std::cos(yaw * 3.14159265f / 180.0f);
        float dz = std::sin(yaw * 3.14159265f / 180.0f);
        float px = x, pz = z, travelled = 0.0f;
        const float step = 0.20f;
        for (int i = 0; i < 500; ++i)
        {
            float tx = px + dx * step, tz = pz + dz * step;
            int gx = (int)std::floor((tx - originX) / CELL);
            int gz = (int)std::floor((tz - originZ) / CELL);
            if (!valid(gx, gz) || isSolid(gx, gz)) break;
            px = tx; pz = tz; travelled += step;
        }
        return travelled;
    }

    bool lineOfSight(float x, float z, float tx, float tz) const
    {
        float ddx = tx - x, ddz = tz - z;
        float dist = std::sqrt(ddx * ddx + ddz * ddz);
        if (dist < 0.001f) return true;
        ddx /= dist; ddz /= dist;
        const float step = 0.20f;
        int steps = (int)(dist / step);
        for (int i = 1; i < steps; ++i)
        {
            float px = x + ddx * step * i, pz = z + ddz * step * i;
            int gx = (int)std::floor((px - originX) / CELL);
            int gz = (int)std::floor((pz - originZ) / CELL);
            if (!valid(gx, gz) || isSolid(gx, gz)) return false;
        }
        return true;
    }

    float bestOpenYaw(float x, float z) const
    {
        static const float yaws[4] = { -90.0f, 0.0f, 90.0f, 180.0f };
        float best = -90.0f, bestScore = -1.0f;
        for (float y : yaws)
        {
            float clear = clearDepthAlongYaw(x, z, y);
            if (clear > bestScore) { bestScore = clear; best = y; }
        }
        return best;
    }

    float bestYawAt(float x, float z, int& outDepth) const
    {
        static const float yaws[4] = { -90.0f, 0.0f, 90.0f, 180.0f };
        outDepth = 0;
        float best = -90.0f, bestScore = -1.0f;
        for (float y : yaws)
        {
            float clear = clearDepthAlongYaw(x, z, y);
            if (clear > bestScore) { bestScore = clear; best = y; }
        }
        outDepth = (int)(bestScore / CELL);
        return best;
    }

    float corridorYawAt(float x, float z, int prefer = -1) const
    {
        static const float yawOf[4] = { -90.0f, 0.0f, 90.0f, 180.0f };
        int cx = (int)std::floor((x - originX) / CELL);
        int cz = (int)std::floor((z - originZ) / CELL);
        if (!valid(cx, cz)) return -90.0f;
        if (prefer >= 0 && prefer < 4)
        {
            static const int dx[4] = { 0, 1, 0, -1 }, dz[4] = { -1, 0, 1, 0 };
            if (!isSolid(cx + dx[prefer], cz + dz[prefer])) return yawOf[prefer];
        }
        return bestOpenYaw(x, z);
    }

private:
    // ---------- maze ----------
    void resetGrid()
    {
        for (int z = 0; z < GRID_Z; ++z)
            for (int x = 0; x < GRID_X; ++x) solid[x][z] = true;
    }

    void carveMaze(std::mt19937& rng)
    {
        std::vector<std::pair<int,int>> stack;
        int sx = 1, sz = 1;
        solid[sx][sz] = false;
        stack.push_back({ sx, sz });
        static const int dx[4] = { 2, -2, 0, 0 }, dz[4] = { 0, 0, 2, -2 };
        while (!stack.empty())
        {
            int x = stack.back().first, z = stack.back().second;
            int options[4], count = 0;
            for (int d = 0; d < 4; ++d)
            {
                int nx = x + dx[d], nz = z + dz[d];
                if (nx > 0 && nx < GRID_X - 1 && nz > 0 && nz < GRID_Z - 1 && isSolid(nx, nz))
                    options[count++] = d;
            }
            if (count == 0) { stack.pop_back(); continue; }
            int d = options[rng() % count];
            int nx = x + dx[d], nz = z + dz[d];
            solid[x + dx[d] / 2][z + dz[d] / 2] = false;
            solid[nx][nz] = false;
            stack.push_back({ nx, nz });
        }
    }

    void addLoops(std::mt19937& rng)
    {
        int target = 26 + (int)(rng() % 18);
        int made = 0, guard = 0;
        while (made < target && guard++ < 4000)
        {
            bool vertical = (rng() & 1) != 0;
            int x = 1 + (int)(rng() % (GRID_X - 2));
            int z = 1 + (int)(rng() % (GRID_Z - 2));
            if (vertical)
            {
                if (isOpen(x, z) && isOpen(x - 1, z) && isOpen(x + 1, z) && isSolid(x, z))
                { solid[x][z] = false; ++made; }
            }
            else
            {
                if (isOpen(x, z) && isOpen(x, z - 1) && isOpen(x, z + 1) && isSolid(x, z))
                { solid[x][z] = false; ++made; }
            }
        }
    }

    void openCenterHub()
    {
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx)
                if (valid(centerX + dx, centerZ + dz)) solid[centerX + dx][centerZ + dz] = false;
        solid[centerX - 3][centerZ] = false;
        solid[centerX + 3][centerZ] = false;
        solid[centerX][centerZ - 3] = false;
        solid[centerX][centerZ + 3] = false;
    }

    // ---------- elevation plateaus + boundary ramps ----------
    // The maze is split into large Voronoi regions at discrete ALTITUDES.
    // Inside a region the floor is a truly flat plane at that altitude; where
    // two regions of different altitude meet, a short ~60deg ramp connects them.
    // Climbing a ramp therefore reaches a HIGHER flat area that continues
    // (a real elevation change), never a bump that descends back to the start.
    void buildHeightField(std::mt19937& rng)
    {
        std::fill(fieldH.begin(), fieldH.end(), 0.0f);

        const int SX = 7, SZ = 9;                  // altitude regions
        struct Site { float x, z, h; };
        std::vector<Site> sites;
        const float worldW = GRID_X * CELL, worldD = GRID_Z * CELL;
        const float cellW = worldW / SX, cellD = worldD / SZ;
        std::uniform_real_distribution<float> jitter(0.22f, 0.78f);
        // Five discrete altitude levels; neighbouring regions differ by at
        // most one level -> a walkable staircase of distinct elevations.
        const float LEVELS[5] = { -1.5f, -0.75f, 0.0f, 0.75f, 1.5f };

        for (int j = 0; j < SZ; ++j)
            for (int i = 0; i < SX; ++i)
                sites.push_back({ originX + (i + jitter(rng)) * cellW,
                                  originZ + (j + jitter(rng)) * cellD, 0.0f });

        std::vector<int> lvl(sites.size(), 2);
        float spawnX = originX + (centerX + 0.5f) * CELL;
        float spawnZ = originZ + (centerZ + 0.5f) * CELL;
        for (size_t k = 0; k < sites.size(); ++k)
        {
            float dx = sites[k].x - spawnX, dz = sites[k].z - spawnZ;
            if (std::sqrt(dx*dx + dz*dz) < CELL * 4.0f) { lvl[k] = 2; continue; } // flat spawn plateau
            lvl[k] = (int)(rng() % 5);
        }
        // Guarantee a high and a low altitude exist (far from spawn).
        lvl[0] = 4;
        lvl[sites.size() - 1] = 0;
        // Relax so adjacent region levels differ by at most one step.
        for (int pass = 0; pass < 3; ++pass)
            for (int j = 0; j < SZ; ++j)
                for (int i = 0; i < SX; ++i)
                {
                    int k = j * SX + i;
                    if (i > 0 && std::abs(lvl[k] - lvl[k-1]) > 1)
                        lvl[k] = lvl[k-1] + (lvl[k] > lvl[k-1] ? 1 : -1);
                    if (j > 0 && std::abs(lvl[k] - lvl[k-SX]) > 1)
                        lvl[k] = lvl[k-SX] + (lvl[k] > lvl[k-SX] ? 1 : -1);
                }
        for (size_t k = 0; k < sites.size(); ++k) sites[k].h = LEVELS[lvl[k]];

        const float TAN60 = 1.7320508f;
        const float step = CELL / SUB;
        for (int iz = 0; iz < HZ; ++iz)
            for (int ix = 0; ix < HX; ++ix)
            {
                float wx = originX + ix * step, wz = originZ + iz * step;
                float d1 = 1e12f, d2 = 1e12f, h1 = 0.0f, h2 = 0.0f;
                for (const Site& s : sites)
                {
                    float dx = wx - s.x, dz = wz - s.z;
                    float d = dx*dx + dz*dz;           // squared distance
                    if (d < d1) { d2 = d1; h2 = h1; d1 = d; h1 = s.h; }
                    else if (d < d2) { d2 = d; h2 = s.h; }
                }
                float h;
                float dh = std::fabs(h1 - h2);
                if (dh < 1e-4f) h = h1;                // flat plateau interior
                else
                {
                    // distance gap ~= dB - dA across the Voronoi boundary
                    float gap = d2 - d1;
                    float distGap = gap / (2.0f * std::sqrt(d1) + 1e-3f);
                    float run = dh / (2.0f * TAN60);   // half-run for 60 deg slope
                    float t = std::max(0.0f, std::min(1.0f, distGap / run));
                    h = 0.5f * (h1 + h2) + 0.5f * (h1 - h2) * t;
                }
                h += 0.012f * std::sin(wx * 0.9f) * std::cos(wz * 0.8f); // faint texture
                fieldH[iz * HX + ix] = std::max(-FLOOR_AMP, std::min(FLOOR_AMP, h));
            }

        // Flat sealed border.
        for (int iz = 0; iz < HZ; ++iz)
            for (int ix = 0; ix < HX; ++ix)
                if (ix == 0 || iz == 0 || ix == HX - 1 || iz == HZ - 1)
                    fieldH[iz * HX + ix] = 0.0f;
    }

    bool validateLayout()
    {
        statOpenCells = statCorridors = statTurns = statBranches = statFlatCells = statSteepCells = 0;
        statMinH = 1e9f; statMaxH = -1e9f;

        bool seen[GRID_X][GRID_Z];
        for (int z = 0; z < GRID_Z; ++z)
            for (int x = 0; x < GRID_X; ++x) seen[x][z] = false;
        std::vector<std::pair<int,int>> q;
        q.push_back({ centerX, centerZ });
        seen[centerX][centerZ] = true;
        int reached = 0;
        while (!q.empty())
        {
            auto c = q.back(); q.pop_back(); ++reached;
            static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
            for (int d = 0; d < 4; ++d)
            {
                int nx = c.first + dx[d], nz = c.second + dz[d];
                if (isOpen(nx, nz) && !seen[nx][nz]) { seen[nx][nz] = true; q.push_back({ nx, nz }); }
            }
        }
        for (int z = 0; z < GRID_Z; ++z)
            for (int x = 0; x < GRID_X; ++x) if (isOpen(x, z)) ++statOpenCells;
        statConnected = (reached == statOpenCells);

        for (int z = 0; z < GRID_Z; ++z)
        {
            int run = 0;
            for (int x = 0; x < GRID_X; ++x)
            { if (isOpen(x, z)) ++run; else { if (run >= 3) ++statCorridors; run = 0; } }
            if (run >= 3) ++statCorridors;
        }
        for (int x = 0; x < GRID_X; ++x)
        {
            int run = 0;
            for (int z = 0; z < GRID_Z; ++z)
            { if (isOpen(x, z)) ++run; else { if (run >= 3) ++statCorridors; run = 0; } }
            if (run >= 3) ++statCorridors;
        }

        for (int z = 1; z < GRID_Z - 1; ++z)
            for (int x = 1; x < GRID_X - 1; ++x)
            {
                if (!isOpen(x, z)) continue;
                int n = isOpen(x, z - 1), s = isOpen(x, z + 1);
                int w = isOpen(x - 1, z), e = isOpen(x + 1, z);
                if (n + s + w + e >= 3) ++statBranches;
                if ((n || s) && (w || e) && !(n && s) && !(w && e)) ++statTurns;
            }

        const float ds = 0.55f;
        for (int z = 1; z < GRID_Z - 1; ++z)
            for (int x = 1; x < GRID_X - 1; ++x)
            {
                if (!isOpen(x, z)) continue;
                float px = originX + (x + 0.5f) * CELL;
                float pz = originZ + (z + 0.5f) * CELL;
                float h = floorAt(px, pz);
                statMinH = std::min(statMinH, h);
                statMaxH = std::max(statMaxH, h);
                if (std::fabs(h) < 0.06f) ++statFlatCells;
                float hx = (floorAt(px + ds, pz) - floorAt(px - ds, pz)) / (2 * ds);
                float hz = (floorAt(px, pz + ds) - floorAt(px, pz - ds)) / (2 * ds);
                float deg = std::atan(std::sqrt(hx * hx + hz * hz)) * 180.0f / 3.14159265f;
                if (deg > 45.0f) ++statSteepCells;
            }

        return statConnected
            && statOpenCells > 200
            && statCorridors >= 6
            && statTurns >= 8
            && statBranches >= 1
            && statMinH < -0.60f
            && statMaxH > 0.60f
            && (statMaxH - statMinH) > 1.5f
            && statFlatCells >= 20
            && statSteepCells >= 3
            && isOpen(centerX - 1, centerZ) && isOpen(centerX + 1, centerZ)
            && isOpen(centerX, centerZ - 1) && isOpen(centerX, centerZ + 1);
    }

    void buildExitNavigation()
    {
        exitDist.assign(GRID_X * GRID_Z, -1);
        if (!isOpen(centerX, centerZ)) { exitCX = centerX; exitCZ = centerZ; return; }
        std::vector<int> dist(GRID_X * GRID_Z, -1);
        std::vector<std::pair<int,int>> q;
        dist[centerZ * GRID_X + centerX] = 0;
        q.push_back({ centerX, centerZ });
        static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        size_t head = 0;
        while (head < q.size())
        {
            auto c = q[head++];
            int d = dist[c.second * GRID_X + c.first];
            for (int k = 0; k < 4; ++k)
            {
                int nx = c.first + dx[k], nz = c.second + dz[k];
                if (isOpen(nx, nz) && dist[nz * GRID_X + nx] < 0)
                { dist[nz * GRID_X + nx] = d + 1; q.push_back({ nx, nz }); }
            }
        }
        int bestD = -1;
        exitCX = centerX; exitCZ = centerZ;
        for (int z = 1; z < GRID_Z - 1; ++z)
            for (int x = 1; x < GRID_X - 1; ++x)
            {
                int d = dist[z * GRID_X + x];
                if (d > bestD) { bestD = d; exitCX = x; exitCZ = z; }
            }
        std::fill(exitDist.begin(), exitDist.end(), -1);
        q.clear(); head = 0;
        exitDist[exitCZ * GRID_X + exitCX] = 0;
        q.push_back({ exitCX, exitCZ });
        while (head < q.size())
        {
            auto c = q[head++];
            int d = exitDist[c.second * GRID_X + c.first];
            for (int k = 0; k < 4; ++k)
            {
                int nx = c.first + dx[k], nz = c.second + dz[k];
                if (isOpen(nx, nz) && exitDist[nz * GRID_X + nx] < 0)
                { exitDist[nz * GRID_X + nx] = d + 1; q.push_back({ nx, nz }); }
            }
        }
        exitWorld = exitPosition();
    }

    // ---------- geometry ----------
    // Vertex layout: pos(3) + normal(3) + uv(2) + type(1) + dir(1) = 10 floats.
    void pushVert(float x, float y, float z, float nx, float ny, float nz,
                  float u, float v, float type, float dir = 0.0f)
    {
        vertices.insert(vertices.end(), { x, y, z, nx, ny, nz, u, v, type, dir });
    }

    void quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d,
              const glm::vec3& n, float ua, float va, float ub, float vb, float type,
              float dir = 0.0f)
    {
        pushVert(a.x, a.y, a.z, n.x, n.y, n.z, ua, va, type, dir);
        pushVert(b.x, b.y, b.z, n.x, n.y, n.z, ub, va, type, dir);
        pushVert(c.x, c.y, c.z, n.x, n.y, n.z, ub, vb, type, dir);
        pushVert(a.x, a.y, a.z, n.x, n.y, n.z, ua, va, type, dir);
        pushVert(c.x, c.y, c.z, n.x, n.y, n.z, ub, vb, type, dir);
        pushVert(d.x, d.y, d.z, n.x, n.y, n.z, ua, vb, type, dir);
    }

    void wallBox(float ax, float az, float bx, float bz, float base, float hgt)
    {
        const float t = WALL_T * 0.5f;
        bool alongX = std::fabs(az - bz) < 1e-4f;
        if (alongX)
        {
            float ua = ax * 0.45f, ub = bx * 0.45f;
            float va = base * 0.5f, vb = (base + hgt) * 0.5f;
            float zA = az - t, zB = az + t;
            quad(glm::vec3(ax,base,zA), glm::vec3(bx,base,zA),
                 glm::vec3(bx,base+hgt,zA), glm::vec3(ax,base+hgt,zA),
                 glm::vec3(0,0,-1), ua,va,ub,vb,1.0f);
            quad(glm::vec3(bx,base,zB), glm::vec3(ax,base,zB),
                 glm::vec3(ax,base+hgt,zB), glm::vec3(bx,base+hgt,zB),
                 glm::vec3(0,0,1), ua,va,ub,vb,1.0f);
            quad(glm::vec3(ax,base,zA), glm::vec3(ax,base,zB),
                 glm::vec3(ax,base+hgt,zB), glm::vec3(ax,base+hgt,zA),
                 glm::vec3(-1,0,0), 0,0,WALL_T,hgt,1.0f);
            quad(glm::vec3(bx,base,zB), glm::vec3(bx,base,zA),
                 glm::vec3(bx,base+hgt,zA), glm::vec3(bx,base+hgt,zB),
                 glm::vec3(1,0,0), 0,0,WALL_T,hgt,1.0f);
            quad(glm::vec3(ax,base+hgt,zA), glm::vec3(ax,base+hgt,zB),
                 glm::vec3(bx,base+hgt,zB), glm::vec3(bx,base+hgt,zA),
                 glm::vec3(0,1,0), 0,0,WALL_T,WALL_T,1.0f);
        }
        else
        {
            float ua = az * 0.45f, ub = bz * 0.45f;
            float va = base * 0.5f, vb = (base + hgt) * 0.5f;
            float xA = ax - t, xB = ax + t;
            quad(glm::vec3(xA,base,az), glm::vec3(xA,base,bz),
                 glm::vec3(xA,base+hgt,bz), glm::vec3(xA,base+hgt,az),
                 glm::vec3(-1,0,0), ua,va,ub,vb,1.0f);
            quad(glm::vec3(xB,base,bz), glm::vec3(xB,base,az),
                 glm::vec3(xB,base+hgt,az), glm::vec3(xB,base+hgt,bz),
                 glm::vec3(1,0,0), ua,va,ub,vb,1.0f);
            quad(glm::vec3(xB,base,az), glm::vec3(xA,base,az),
                 glm::vec3(xA,base+hgt,az), glm::vec3(xB,base+hgt,az),
                 glm::vec3(0,0,-1), 0,0,WALL_T,hgt,1.0f);
            quad(glm::vec3(xA,base,bz), glm::vec3(xB,base,bz),
                 glm::vec3(xB,base+hgt,bz), glm::vec3(xA,base+hgt,bz),
                 glm::vec3(0,0,1), 0,0,WALL_T,hgt,1.0f);
            quad(glm::vec3(xA,base+hgt,az), glm::vec3(xA,base+hgt,bz),
                 glm::vec3(xB,base+hgt,bz), glm::vec3(xB,base+hgt,az),
                 glm::vec3(0,1,0), 0,0,WALL_T,WALL_T,1.0f);
        }
    }

    void lampBar(float cx, float cz, float h)
    {
        const float y = h - 0.10f;
        float len = CELL * 0.72f;
        int tubes = 4;
        float gap = 0.14f;
        for (int i = 0; i < tubes; ++i)
        {
            float off = (i - (tubes - 1) * 0.5f) * gap;
            float x0 = cx - off - 0.035f, x1 = cx - off + 0.035f;
            float z0 = cz - len * 0.5f, z1 = cz + len * 0.5f;
            quad(glm::vec3(x0,y,z0), glm::vec3(x1,y,z0),
                 glm::vec3(x1,y,z1), glm::vec3(x0,y,z1),
                 glm::vec3(0,-1,0), 0,0,1,1,3.0f);
        }
        lights.push_back(glm::vec3(cx, y - 0.25f, cz));
    }

    // One painted horror symbol decal on a wall face. variant 0..9 selects
    // the glyph in the fragment shader; dir carries the encoded variant.
    void symbolDecal(float wx, float wy, float wz, float nx, float ny, float nz,
                     float halfW, float halfH, int variant)
    {
        glm::vec3 n(nx, ny, nz);
        glm::vec3 up(0.0f, 1.0f, 0.0f);
        glm::vec3 right = glm::normalize(glm::cross(up, n));
        glm::vec3 P(wx + n.x * 0.014f, wy + n.y * 0.014f, wz + n.z * 0.014f);
        glm::vec3 rx = right * halfW, uy = up * halfH;
        float dir = -1000.0f - (float)variant * 10.0f;
        quad(P - rx - uy, P + rx - uy, P + rx + uy, P - rx + uy,
             n, 0.0f, 0.0f, 1.0f, 1.0f, 5.0f, dir);
    }

    void buildWallSymbols(std::mt19937& rng)
    {
        std::uniform_real_distribution<float> ud(0.0f, 1.0f);
        const float base = -FLOOR_AMP - 0.35f;
        for (int cz = 1; cz < GRID_Z - 1; ++cz)
            for (int cx = 1; cx < GRID_X - 1; ++cx)
            {
                if (!isSolid(cx, cz)) continue;
                auto face = [&](int ox, int oz, float wx, float wz,
                                float nx, float ny, float nz)
                {
                    if (ud(rng) > 0.55f) return;
                    float fy = floorAt(wx, wz) + 1.45f;
                    int variant = (int)(rng() % 10);
                    symbolDecal(wx, fy, wz, nx, ny, nz,
                                CELL * 0.22f, 0.52f, variant);
                    (void)ox; (void)oz;
                };
                if (!isSolid(cx, cz - 1))
                    face(cx, cz - 1, originX + (cx + 0.5f) * CELL,
                         originZ + cz * CELL - 0.01f, 0.0f, 0.0f, -1.0f);
                if (!isSolid(cx, cz + 1))
                    face(cx, cz + 1, originX + (cx + 0.5f) * CELL,
                         originZ + (cz + 1) * CELL + 0.01f, 0.0f, 0.0f, 1.0f);
                if (!isSolid(cx - 1, cz))
                    face(cx - 1, cz, originX + cx * CELL - 0.01f,
                         originZ + (cz + 0.5f) * CELL, -1.0f, 0.0f, 0.0f);
                if (!isSolid(cx + 1, cz))
                    face(cx + 1, cz, originX + (cx + 1) * CELL + 0.01f,
                         originZ + (cz + 0.5f) * CELL, 1.0f, 0.0f, 0.0f);
            }
        (void)base;
    }

    // A tiny axis-aligned box used to assemble scattered props.
    void propBox(float cx, float cy, float cz, float sx, float sy, float sz, int kind)
    {
        float x0 = cx - sx * 0.5f, x1 = cx + sx * 0.5f;
        float y0 = cy, y1 = cy + sy;
        float z0 = cz - sz * 0.5f, z1 = cz + sz * 0.5f;
        float d = (float)kind;
        quad(glm::vec3(x0,y0,z0), glm::vec3(x1,y0,z0),
             glm::vec3(x1,y1,z0), glm::vec3(x0,y1,z0),
             glm::vec3(0,0,-1), 0,0,1,1,7.0f,d);
        quad(glm::vec3(x1,y0,z1), glm::vec3(x0,y0,z1),
             glm::vec3(x0,y1,z1), glm::vec3(x1,y1,z1),
             glm::vec3(0,0,1), 0,0,1,1,7.0f,d);
        quad(glm::vec3(x0,y0,z1), glm::vec3(x0,y0,z0),
             glm::vec3(x0,y1,z0), glm::vec3(x0,y1,z1),
             glm::vec3(-1,0,0), 0,0,1,1,7.0f,d);
        quad(glm::vec3(x1,y0,z0), glm::vec3(x1,y0,z1),
             glm::vec3(x1,y1,z1), glm::vec3(x1,y1,z0),
             glm::vec3(1,0,0), 0,0,1,1,7.0f,d);
        quad(glm::vec3(x0,y1,z0), glm::vec3(x1,y1,z0),
             glm::vec3(x1,y1,z1), glm::vec3(x0,y1,z1),
             glm::vec3(0,1,0), 0,0,1,1,7.0f,d);
    }

    // Scatter small props (clothes, shoes, hat, dirt mound, bones) near walls
    // in dead-end / corner cells. They are decorative only (no collision).
    void buildProps(std::mt19937& rng)
    {
        std::uniform_real_distribution<float> pos(0.25f, 0.75f);
        std::uniform_real_distribution<float> rot(0.0f, 1.0f);
        int placed = 0;
        const int maxProps = 90;
        for (int cz = 2; cz < GRID_Z - 2 && placed < maxProps; ++cz)
            for (int cx = 2; cx < GRID_X - 2 && placed < maxProps; ++cx)
            {
                if (!isOpen(cx, cz)) continue;
                if (std::abs(cx - centerX) <= 3 && std::abs(cz - centerZ) <= 3) continue;
                int open = openCountAt(originX + (cx + 0.5f) * CELL,
                                       originZ + (cz + 0.5f) * CELL);
                if (open > 2) continue; // corners and dead ends only
                if (rng() % 100 > 24) continue; // about one quarter of corners

                float wx = originX + (cx + pos(rng)) * CELL;
                float wz = originZ + (cz + pos(rng)) * CELL;
                float gy = floorAt(wx, wz);
                int kind = (int)(rng() % 5);
                bool swap = rot(rng) < 0.5f;

                if (kind == 0) // folded clothes
                {
                    propBox(wx, gy + 0.01f, wz, swap ? 0.28f : 0.62f, 0.10f, swap ? 0.62f : 0.28f, 0);
                    propBox(wx + 0.08f, gy + 0.11f, wz - 0.05f, 0.34f, 0.07f, 0.24f, 0);
                }
                else if (kind == 1) // pair of shoes
                {
                    propBox(wx - 0.16f, gy + 0.01f, wz, swap ? 0.18f : 0.20f, 0.13f, swap ? 0.20f : 0.44f, 1);
                    propBox(wx + 0.16f, gy + 0.01f, wz + 0.06f, swap ? 0.18f : 0.20f, 0.13f, swap ? 0.20f : 0.44f, 1);
                }
                else if (kind == 2) // hat
                {
                    propBox(wx, gy + 0.01f, wz, 0.42f, 0.05f, 0.42f, 2);
                    propBox(wx, gy + 0.06f, wz, 0.26f, 0.15f, 0.26f, 2);
                }
                else if (kind == 3) // dirt mound
                {
                    propBox(wx, gy + 0.01f, wz, 0.70f, 0.10f, 0.60f, 3);
                    propBox(wx + 0.06f, gy + 0.11f, wz - 0.03f, 0.44f, 0.10f, 0.38f, 3);
                    propBox(wx - 0.03f, gy + 0.21f, wz + 0.02f, 0.22f, 0.08f, 0.20f, 3);
                }
                else // scattered bones
                {
                    propBox(wx - 0.12f, gy + 0.01f, wz, 0.08f, 0.07f, 0.46f, 4);
                    propBox(wx + 0.10f, gy + 0.01f, wz + 0.12f, 0.08f, 0.07f, 0.34f, 4);
                    propBox(wx + 0.02f, gy + 0.01f, wz - 0.18f, 0.20f, 0.16f, 0.20f, 4);
                }
                ++placed;
            }
    }

    struct WallRun { bool alongX; float fixed; float a0, a1; float base, hgt; };
    struct RunKey
    {
        int axis, fixed, hgt;
        bool operator<(const RunKey& o) const
        {
            if (axis != o.axis) return axis < o.axis;
            if (fixed != o.fixed) return fixed < o.fixed;
            return hgt < o.hgt;
        }
    };

    void buildGeometry(std::mt19937& rng)
    {
        vertices.clear();
        lights.clear();
        int lampMod = 2 + (int)(rng() % 2);
        std::vector<WallRun> runs;
        runs.reserve(8192);
        const float subStep = CELL / SUB;

        for (int cz = 0; cz < GRID_Z; ++cz)
            for (int cx = 0; cx < GRID_X; ++cx)
            {
                float x0 = originX + cx * CELL, z0 = originZ + cz * CELL;

                // Floor rendered at the exact same sub-cell resolution as
                // floorAt(), so a 60 degree ramp is literally visible.
                for (int sz = 0; sz < SUB; ++sz)
                    for (int sx = 0; sx < SUB; ++sx)
                    {
                        int i0 = cx * SUB + sx, i1 = i0 + 1;
                        int j0 = cz * SUB + sz, j1 = j0 + 1;
                        float ax = originX + i0 * subStep, bx = originX + i1 * subStep;
                        float az = originZ + j0 * subStep, bz = originZ + j1 * subStep;
                        float h00 = nodeHeight(i0, j0), h10 = nodeHeight(i1, j0);
                        float h01 = nodeHeight(i0, j1), h11 = nodeHeight(i1, j1);
                        glm::vec3 f0(ax,h00,az), f1(bx,h10,az), f2(bx,h11,bz), f3(ax,h01,bz);
                        glm::vec3 fn = glm::normalize(glm::cross(f1 - f0, f3 - f0));
                        if (fn.y < 0) fn = -fn;
                        float floorType = isExitCell(cx, cz) && sx == 0 && sz == 0 ? 6.0f : 0.0f;
                        quad(f0, f3, f2, f1, fn, ax * 0.5f, az * 0.5f,
                             bx * 0.5f, bz * 0.5f, floorType);
                    }

                glm::vec3 c0(x0, CEIL_H, z0), c1(x0 + CELL, CEIL_H, z0),
                          c2(x0 + CELL, CEIL_H, z0 + CELL), c3(x0, CEIL_H, z0 + CELL);
                quad(c0, c1, c2, c3, glm::vec3(0,-1,0), x0 / 1.2f, z0 / 1.2f,
                     (x0 + CELL) / 1.2f, (z0 + CELL) / 1.2f, 2.0f);

                if (!solid[cx][cz])
                {
                    if ((cx % 2 == 1) && (cz % 2 == 1) && (((cx + cz) / 2) % lampMod == 0))
                        lampBar(x0 + CELL * 0.5f, z0 + CELL * 0.5f, CEIL_H);
                    continue;
                }

                float base = -FLOOR_AMP - 0.35f;
                float hgt = CEIL_H - base;
                if (!isSolid(cx, cz - 1)) runs.push_back({ true,  z0, x0, x0 + CELL, base, hgt });
                if (!isSolid(cx, cz + 1)) runs.push_back({ true,  z0 + CELL, x0, x0 + CELL, base, hgt });
                if (!isSolid(cx - 1, cz)) runs.push_back({ false, x0, z0, z0 + CELL, base, hgt });
                if (!isSolid(cx + 1, cz)) runs.push_back({ false, x0 + CELL, z0, z0 + CELL, base, hgt });

                float ty = base + hgt - 0.02f;
                quad(glm::vec3(x0,ty,z0), glm::vec3(x0+CELL,ty,z0),
                     glm::vec3(x0+CELL,ty,z0+CELL), glm::vec3(x0,ty,z0+CELL),
                     glm::vec3(0,1,0), x0 * 0.5f, z0 * 0.5f,
                     (x0+CELL) * 0.5f, (z0+CELL) * 0.5f, 1.0f);
            }

        std::map<RunKey, std::vector<WallRun>> groups;
        for (const WallRun& r : runs)
        {
            RunKey k{ r.alongX ? 0 : 1, (int)std::lround(r.fixed * 100.0f),
                      (int)std::lround(r.hgt * 100.0f) };
            groups[k].push_back(r);
        }
        for (auto& kv : groups)
        {
            std::vector<WallRun>& v = kv.second;
            std::sort(v.begin(), v.end(), [](const WallRun& a, const WallRun& b) {
                return a.a0 < b.a0;
            });
            WallRun cur = v[0];
            for (size_t i = 1; i < v.size(); ++i)
            {
                const WallRun& r = v[i];
                if (r.a0 <= cur.a1 + 0.02f && std::fabs(r.base - cur.base) < 0.45f)
                {
                    cur.a1 = std::max(cur.a1, r.a1);
                    cur.base = std::min(cur.base, r.base);
                }
                else
                {
                    wallBox(cur.alongX ? cur.a0 : cur.fixed, cur.alongX ? cur.fixed : cur.a0,
                            cur.alongX ? cur.a1 : cur.fixed, cur.alongX ? cur.fixed : cur.a1,
                            cur.base, cur.hgt);
                    cur = r;
                }
            }
            wallBox(cur.alongX ? cur.a0 : cur.fixed, cur.alongX ? cur.fixed : cur.a0,
                    cur.alongX ? cur.a1 : cur.fixed, cur.alongX ? cur.fixed : cur.a1,
                    cur.base, cur.hgt);
        }

        buildWallSymbols(rng);
        buildProps(rng);
    }

    void placeFloaters(std::mt19937& rng)
    {
        floaterPositions.clear();
        if (lights.empty()) return;
        std::uniform_int_distribution<size_t> lidx(0, lights.size() - 1);
        for (int i = 0; i < 3; ++i)
        {
            glm::vec3 base = lights[lidx(rng)];
            floaterPositions.push_back(base + glm::vec3(1.1f, -1.7f, 0.0f));
        }
    }
};

#endif
