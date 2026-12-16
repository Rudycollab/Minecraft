/*
 * worldgen.c - 世界生成實作（feat/world-gen）
 *
 * 地形風格：平原＋山丘（使用者選定）
 *   - 大尺度低頻雜訊 -> 平原緩起伏
 *   - 中尺度雜訊平方 -> 山谷平緩、山丘突出
 *   - 海平面 y=4：低於海平面的空間填水，岸邊（含淺水）鋪沙
 *   - 樹木：僅長於草地、約 0.5% 密度（hash 決定，確定性生成）
 *   - 洞穴：3D 雜訊挖空表層下地層（保留表層兩格）
 *   - 礦脈：深度帶＋3D 雜訊（煤淺／鐵中／金深／鑽石最深）
 *   - 岩漿：深層洞穴（y<=3）底部積岩漿湖
 *
 * 所有雜訊皆為純函式（只依賴座標），同一座標永遠生成相同地形，
 * 因此重複呼叫、跨 chunk 邊界、之後的存檔讀取都能保持一致。
 */
#include "worldgen.h"
#include "Minecraft.h"
#include <math.h>
#include <stdlib.h>

/* ============================================================
 * 雜訊：hash-based value noise + 多層八度疊加（FBM）
 * ============================================================ */

/* 二維整數雜湊：決定性、分佈均勻，負座標安全 */
static u32 Hash2D(int x, int z)
{
    u32 n = (u32)x * 374761393u + (u32)z * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return n ^ (n >> 16);
}

/* Value noise：格點雜湊值 + smoothstep 雙線性插值，回傳 [0,1) */
static float ValueNoise(float x, float z)
{
    int xi = (int)floorf(x);
    int zi = (int)floorf(z);
    float fx = x - (float)xi;
    float fz = z - (float)zi;

    float u = fx * fx * (3.0f - 2.0f * fx);   /* smoothstep */
    float v = fz * fz * (3.0f - 2.0f * fz);

    float v00 = (float)(Hash2D(xi,       zi)       & 0xFFFFFF) / 16777216.0f;
    float v10 = (float)(Hash2D(xi + 1,   zi)       & 0xFFFFFF) / 16777216.0f;
    float v01 = (float)(Hash2D(xi,       zi + 1)   & 0xFFFFFF) / 16777216.0f;
    float v11 = (float)(Hash2D(xi + 1,   zi + 1)   & 0xFFFFFF) / 16777216.0f;

    float a = v00 + (v10 - v00) * u;
    float b = v01 + (v11 - v01) * u;
    return a + (b - a) * v;
}

/* 分數布朗運動：多層八度疊加後歸一化，回傳 [0,1) */
static float FBM(float x, float z, int octaves)
{
    float sum = 0.0f, amp = 1.0f, norm = 0.0f;
    float freq = 1.0f;

    for (int i = 0; i < octaves; i++) {
        sum  += amp * ValueNoise(x * freq, z * freq);
        norm += amp;
        amp  *= 0.5f;
        freq *= 2.0f;
    }
    return sum / norm;
}

/* 三維整數雜湊：洞穴／礦脈用（負座標安全、確定性） */
static u32 Hash3D(int x, int y, int z)
{
    u32 n = (u32)x * 374761393u
          + (u32)y * 668265263u
          + (u32)z * 1013904223u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return n ^ (n >> 16);
}

/* Value noise 3D：立方體格點雜湊 + smoothstep 三線性插值，回傳 [0,1) */
static float ValueNoise3D(float x, float y, float z)
{
    int xi = (int)floorf(x);
    int yi = (int)floorf(y);
    int zi = (int)floorf(z);
    float fx = x - (float)xi;
    float fy = y - (float)yi;
    float fz = z - (float)zi;

    float u = fx * fx * (3.0f - 2.0f * fx);
    float v = fy * fy * (3.0f - 2.0f * fy);
    float w = fz * fz * (3.0f - 2.0f * fz);

    #define CORNER(dx, dy, dz) \
        ((float)(Hash3D(xi + (dx), yi + (dy), zi + (dz)) & 0xFFFFFF) / 16777216.0f)

    float c000 = CORNER(0, 0, 0), c100 = CORNER(1, 0, 0);
    float c010 = CORNER(0, 1, 0), c110 = CORNER(1, 1, 0);
    float c001 = CORNER(0, 0, 1), c101 = CORNER(1, 0, 1);
    float c011 = CORNER(0, 1, 1), c111 = CORNER(1, 1, 1);
    #undef CORNER

    float x00 = c000 + (c100 - c000) * u;
    float x10 = c010 + (c110 - c010) * u;
    float x01 = c001 + (c101 - c001) * u;
    float x11 = c011 + (c111 - c011) * u;

    float y0 = x00 + (x10 - x00) * v;
    float y1 = x01 + (x11 - x01) * v;
    return y0 + (y1 - y0) * w;
}

/* 三維 FBM：回傳 [0,1) */
static float FBM3D(float x, float y, float z, int octaves)
{
    float sum = 0.0f, amp = 1.0f, norm = 0.0f;
    float freq = 1.0f;

    for (int i = 0; i < octaves; i++) {
        sum  += amp * ValueNoise3D(x * freq, y * freq, z * freq);
        norm += amp;
        amp  *= 0.5f;
        freq *= 2.0f;
    }
    return sum / norm;
}

/* ============================================================
 * 地形高度圖
 * ============================================================ */

/* 回傳 (x, z) 的地表高度（含），介於 MIN_HEIGHT..MAX_HEIGHT */
static int TerrainHeight(int x, int z)
{
    float fx = (float)x;
    float fz = (float)z;

    /* 大尺度平原起伏（低頻、振幅小） */
    float base  = FBM(fx * 0.008f,              fz * 0.008f,              2);
    /* 中尺度山丘；平方後山谷更平緩、山峰更突出 */
    float hills = FBM(fx * 0.025f + 137.5f,     fz * 0.025f + 91.3f,      3);

    float h = (float)WORLDGEN_MIN_HEIGHT
            + base * 3.0f
            + hills * hills * 12.0f;

    if (h < (float)WORLDGEN_MIN_HEIGHT) h = (float)WORLDGEN_MIN_HEIGHT;
    if (h > (float)WORLDGEN_MAX_HEIGHT) h = (float)WORLDGEN_MAX_HEIGHT;
    return (int)(h + 0.5f);
}

/* ============================================================
 * 樹木
 * ============================================================ */

/* 在 (x, z) 種一棵樹；y 為地表（草）上方第一格 */
static void PlaceTree(BlockWorld *world, int x, int y, int z)
{
    /* 樹幹高度 4～5（依座標決定） */
    int trunkH   = 4 + (int)(Hash2D(x + 77, z - 33) & 1u);
    int trunkTop = y + trunkH - 1;

    for (int i = 0; i < trunkH; i++)
        BlockWorld_Set(world, x, y + i, z, BLOCK_WOOD);

    /* 樹冠：底部兩層半徑 2（去四角）＋頂層半徑 1 */
    for (int dy = -1; dy <= 1; dy++) {
        int r = (dy < 1) ? 2 : 1;
        for (int dx = -r; dx <= r; dx++) {
            for (int dz = -r; dz <= r; dz++) {
                if (dx == 0 && dz == 0 && dy <= 0) continue;   /* 樹幹位置 */
                if (dy < 1 && abs(dx) == r && abs(dz) == r)
                    continue;                                   /* 去四角 */
                BlockWorld_Set(world, x + dx, trunkTop + dy, z + dz,
                               BLOCK_LEAVES);
            }
        }
    }
}

/* ============================================================
 * 洞穴／礦脈／岩漿
 * ============================================================ */

/* 洞穴判定：3D FBM 超過閾值即挖空（純函式，確定性） */
static bool IsCave(int x, int y, int z)
{
    float n = FBM3D((float)x * 0.07f,
                    (float)y * 0.11f,
                    (float)z * 0.07f, 2);
    return n > 0.54f;
}

/* 礦脈判定：單一雜訊場＋深度帶＋閾值；回傳要置換的礦石（無則 BLOCK_AIR）。
 * 所有礦石共用同一雜訊場，分佈形狀一致，閾值越高礦越少，
 * 確保層級：煤（最常見）＞鐵＞金＞鑽石（最稀有）。
 * 只作用在石頭上（呼叫端檢查）。 */
static BlockID OreAt(int x, int y, int z, int h)
{
    if (y < 1 || y > h - 2) return BLOCK_AIR;

    /* 單一雜訊場：所有礦石共用，閾值控制稀有度 */
    float n = FBM3D((float)x * 0.15f + 13.7f,
                    (float)y * 0.15f + 29.3f,
                    (float)z * 0.15f + 47.1f, 2);

    /* 四種閾值（0.48/0.62/0.68/0.78）。檢查順序由稀有到常見
     * （鑽石→金→鐵→煤），每種礦拿到「自身閾值～上一種閾值」的殼層。
     * 煤的殼層（0.48~0.62）最寬、數量最多；鑽石殼層（>0.78）最窄、最稀有，
     * 確保層級：煤＞鐵＞金＞鑽石。 */
    /* 鑽石：最深層、最稀有（最高閾值） */
    if (y <= 5 && n > 0.78f) return BLOCK_DIAMOND_ORE;
    /* 金礦：深層 */
    if (y <= 8 && n > 0.68f) return BLOCK_GOLD_ORE;
    /* 鐵礦：中層 */
    if (y <= 12 && n > 0.62f) return BLOCK_IRON_ORE;
    /* 煤礦：淺～中層、最常見（最低閾值，殼層最寬） */
    if (y >= 2 && n > 0.48f) return BLOCK_COAL_ORE;

    return BLOCK_AIR;
}

/* 岩漿湖判定：深層洞穴（y<=3）的空氣、且下方為實心地層 → 填岩漿。
 * 一般地形 y<=h-2 皆為實心地層，故只有被挖出的洞穴符合。 */
static bool ShouldLava(const BlockWorld *world, int x, int y, int z, int h)
{
    if (y < 1 || y > 3 || y >= h - 1) return false;
    u8 below = BlockWorld_Get(world, x, y - 1, z);
    return below == BLOCK_STONE || below == BLOCK_DIRT ||
           below == BLOCK_BEDROCK;
}

/* ============================================================
 * 單格生成
 * ============================================================ */
static void GenerateColumn(BlockWorld *world, int x, int z)
{
    int h = TerrainHeight(x, z);

    /* 地層：基岩(y=0) -> 石頭 -> 泥土(表層下兩格) -> 地表 */
    BlockWorld_Set(world, x, 0, z, BLOCK_BEDROCK);
    for (int y = 1; y <= h - 3; y++)
        BlockWorld_Set(world, x, y, z, BLOCK_STONE);
    for (int y = h - 2; y <= h - 1; y++)
        if (y >= 1)
            BlockWorld_Set(world, x, y, z, BLOCK_DIRT);

    /* 地表：海平面＋1 以下鋪沙（沙灘／淺水），其餘草地 */
    bool beach = h <= WORLDGEN_SEA_LEVEL + 1;
    BlockWorld_Set(world, x, h, z, beach ? BLOCK_SAND : BLOCK_GRASS);

    /* 洞穴：表層下兩格以內保留（y<=h-2），只挖石頭／泥土 */
    for (int y = 1; y <= h - 2; y++) {
        u8 id = BlockWorld_Get(world, x, y, z);
        if ((id == BLOCK_STONE || id == BLOCK_DIRT) && IsCave(x, y, z))
            BlockWorld_Set(world, x, y, z, BLOCK_AIR);
    }

    /* 礦脈：只置換石頭 */
    for (int y = 1; y <= h - 2; y++) {
        if (BlockWorld_Get(world, x, y, z) != BLOCK_STONE) continue;
        BlockID ore = OreAt(x, y, z, h);
        if (ore != BLOCK_AIR)
            BlockWorld_Set(world, x, y, z, ore);
    }

    /* 岩漿：深層洞穴底部 */
    for (int y = 1; y <= h - 2; y++) {
        if (BlockWorld_Get(world, x, y, z) == BLOCK_AIR &&
            ShouldLava(world, x, y, z, h))
            BlockWorld_Set(world, x, y, z, BLOCK_LAVA);
    }

    /* 水：低於海平面的空間填水 */
    if (h < WORLDGEN_SEA_LEVEL) {
        for (int y = h + 1; y <= WORLDGEN_SEA_LEVEL; y++)
            BlockWorld_Set(world, x, y, z, BLOCK_WATER);
    }

    /* 樹：僅草地、稀疏（約 0.5%）、確定性座標雜湊決定 */
    if (!beach &&
        (Hash2D(x, z) % WORLDGEN_TREE_RATE) == 0 &&
        h + 8 <= MC_CHUNK_HEIGHT) {
        PlaceTree(world, x, h + 1, z);
    }
}

/* ============================================================
 * 公開介面
 * ============================================================ */
void WorldGen_Generate(BlockWorld *world,
                       int minChunkX, int maxChunkX,
                       int minChunkZ, int maxChunkZ)
{
    if (!world) return;

    for (int cx = minChunkX; cx <= maxChunkX; cx++) {
        for (int cz = minChunkZ; cz <= maxChunkZ; cz++) {
            for (int lz = 0; lz < MC_CHUNK_SIZE; lz++) {
                for (int lx = 0; lx < MC_CHUNK_SIZE; lx++) {
                    int x = cx * MC_CHUNK_SIZE + lx;
                    int z = cz * MC_CHUNK_SIZE + lz;
                    GenerateColumn(world, x, z);
                }
            }
        }
    }
}