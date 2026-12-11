/*
 * worldgen.c - 世界生成實作（feat/world-gen）
 *
 * 地形風格：平原＋山丘（使用者選定）
 *   - 大尺度低頻雜訊 -> 平原緩起伏
 *   - 中尺度雜訊平方 -> 山谷平緩、山丘突出
 *   - 海平面 y=4：低於海平面的空間填水，岸邊（含淺水）鋪沙
 *   - 樹木：僅長於草地、約 0.5% 密度（hash 決定，確定性生成）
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