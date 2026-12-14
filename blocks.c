/*
 * blocks.c - 方塊系統（feat/blocks）
 *
 * 實作 blocks.h：屬性表、Chunk 儲存、DDA 射線投射、物品欄。
 */
#include "blocks.h"
#include "raymath.h"
#include <stdlib.h>
#include <math.h>
#include <string.h>

/* ============================================================
 * 屬性表
 * ============================================================ */
/* 屬性表：hardness 為破壞所需秒數（0 表示不可破壞／流體） */
static const BlockDef blockDefs[BLOCK_ID_COUNT] = {
    [BLOCK_AIR]     = { "air",     {   0,   0,   0, 255 }, false, true,  false, false, 0.0f },
    [BLOCK_STONE]   = { "stone",   { 125, 125, 125, 255 }, true,  false, false, true,  1.5f },
    [BLOCK_GRASS]   = { "grass",   {  96, 170,  96, 255 }, true,  false, false, true,  0.6f },
    [BLOCK_DIRT]    = { "dirt",    { 134,  96,  67, 255 }, true,  false, false, true,  0.5f },
    [BLOCK_SAND]    = { "sand",    { 210, 190, 130, 255 }, true,  false, false, true,  0.5f },
    [BLOCK_WOOD]    = { "wood",    { 120,  80,  40, 255 }, true,  false, false, true,  1.2f },
    [BLOCK_LEAVES]  = { "leaves",  {  55, 130,  55, 255 }, true,  true,  false, true,  0.2f },
    [BLOCK_WATER]   = { "water",   {  50, 100, 200, 160 }, false, true,  false, false, 0.0f },
    [BLOCK_LAVA]    = { "lava",    { 255, 120,  20, 255 }, false, true,  false, false, 0.0f },
    [BLOCK_BEDROCK] = { "bedrock", {  60,  60,  60, 255 }, true,  false, true,  false, 0.0f },
    /* 動物掉落物：worldgen 不生成；羊毛可放置，肉／羽毛僅為物品 */
    [BLOCK_WOOL]    = { "wool",    { 240, 240, 240, 255 }, true,  false, false, true,  0.3f },
    [BLOCK_BEEF]    = { "beef",    { 200,  80,  80, 255 }, true,  false, false, false, 0.5f },
    [BLOCK_PORK]    = { "pork",    { 235, 150, 150, 255 }, true,  false, false, false, 0.5f },
    [BLOCK_FEATHER] = { "feather", { 250, 250, 250, 255 }, true,  false, false, false, 0.5f },
};

const BlockDef *Blocks_GetDef(BlockID id)
{
    if (id < 0 || id >= BLOCK_ID_COUNT) return &blockDefs[BLOCK_AIR];
    return &blockDefs[id];
}

Color Blocks_Color(BlockID id) { return Blocks_GetDef(id)->color; }

const char *Blocks_Name(BlockID id) { return Blocks_GetDef(id)->name; }

/* ============================================================
 * Chunk 儲存
 *
 * 結構：動態陣列保存已載入 chunk（遍歷用），
 * 查詢採線性搜尋（目前規模小；之後可由 feat/rendering
 * 視需要加空間加速）。
 * ============================================================ */
typedef struct WorldChunk {
    int cx, cz;      /* chunk 座標 */
    Chunk chunk;     /* 16x16x256 = 64KB */
} WorldChunk;

struct BlockWorld {
    WorldChunk *chunks;
    int count;
    int cap;
};

/* 負數無條件捨去除法（chunk 座標計算） */
static int floorDiv(int a, int b)
{
    int d = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) d--;
    return d;
}

/* chunk 內索引：y 外層、z 中層、x 內層 */
static int chunkIndex(int lx, int y, int lz)
{
    return (y * MC_CHUNK_SIZE + lz) * MC_CHUNK_SIZE + lx;
}

BlockWorld *BlockWorld_Create(void)
{
    BlockWorld *w = calloc(1, sizeof(BlockWorld));
    return w;
}

void BlockWorld_Destroy(BlockWorld *world)
{
    if (!world) return;
    free(world->chunks);
    free(world);
}

static const WorldChunk *findChunkAt(const BlockWorld *world, int cx, int cz)
{
    for (int i = 0; i < world->count; i++) {
        if (world->chunks[i].cx == cx && world->chunks[i].cz == cz)
            return &world->chunks[i];
    }
    return NULL;
}

static WorldChunk *findChunk(BlockWorld *world, int cx, int cz)
{
    return (WorldChunk *)findChunkAt(world, cx, cz);
}

/* 取得或建立 chunk（Set 用） */
static WorldChunk *getOrCreateChunk(BlockWorld *world, int cx, int cz)
{
    WorldChunk *c = findChunk(world, cx, cz);
    if (c) return c;

    if (world->count == world->cap) {
        int newCap = world->cap == 0 ? 8 : world->cap * 2;
        WorldChunk *nc = realloc(world->chunks,
                                 (size_t)newCap * sizeof(WorldChunk));
        if (!nc) return NULL;
        world->chunks = nc;
        world->cap = newCap;
    }
    c = &world->chunks[world->count++];
    c->cx = cx;
    c->cz = cz;
    memset(c->chunk.blocks, 0, sizeof(c->chunk.blocks)); /* 0 = AIR */
    return c;
}

u8 BlockWorld_Get(const BlockWorld *world, int x, int y, int z)
{
    if (!world || y < 0 || y >= MC_CHUNK_HEIGHT) return BLOCK_AIR;

    int cx = floorDiv(x, MC_CHUNK_SIZE);
    int cz = floorDiv(z, MC_CHUNK_SIZE);
    const WorldChunk *c = findChunkAt(world, cx, cz);
    if (!c) return BLOCK_AIR;

    int lx = x - cx * MC_CHUNK_SIZE;
    int lz = z - cz * MC_CHUNK_SIZE;
    return c->chunk.blocks[chunkIndex(lx, y, lz)];
}

void BlockWorld_Set(BlockWorld *world, int x, int y, int z, BlockID id)
{
    if (!world || y < 0 || y >= MC_CHUNK_HEIGHT) return;

    int cx = floorDiv(x, MC_CHUNK_SIZE);
    int cz = floorDiv(z, MC_CHUNK_SIZE);
    WorldChunk *c = getOrCreateChunk(world, cx, cz);
    if (!c) return;

    int lx = x - cx * MC_CHUNK_SIZE;
    int lz = z - cz * MC_CHUNK_SIZE;
    c->chunk.blocks[chunkIndex(lx, y, lz)] = (u8)id;
}

int BlockWorld_ChunkCount(const BlockWorld *world)
{
    return world ? world->count : 0;
}

void BlockWorld_ChunkCoord(const BlockWorld *world, int i, int *cx, int *cz)
{
    if (world && i >= 0 && i < world->count) {
        if (cx) *cx = world->chunks[i].cx;
        if (cz) *cz = world->chunks[i].cz;
    }
}

const Chunk *BlockWorld_Chunk(const BlockWorld *world, int i)
{
    if (world && i >= 0 && i < world->count)
        return &world->chunks[i].chunk;
    return NULL;
}

u8 Chunk_Get(const Chunk *chunk, int lx, int y, int lz)
{
    if (!chunk || lx < 0 || lx >= MC_CHUNK_SIZE ||
        lz < 0 || lz >= MC_CHUNK_SIZE ||
        y < 0 || y >= MC_CHUNK_HEIGHT) {
        return BLOCK_AIR;
    }
    return chunk->blocks[chunkIndex(lx, y, lz)];
}

/* ============================================================
 * DDA 射線投射（Amanatides & Woo）
 *
 * 從 origin 沿 dir 走格網，回傳第一個 solid 方塊
 * （水等流體穿透，不可被選取）；
 * hitNormal 為該方塊被進入的面（放置時往外移一格用）。
 * ============================================================ */
bool Blocks_Raycast(const BlockWorld *world, Vector3 origin, Vector3 dir,
                    float maxDist, BlockPos *hitBlock, Vector3 *hitNormal,
                    float *tOut)
{
    if (hitBlock) *hitBlock = (BlockPos){ 0, 0, 0 };
    if (hitNormal) *hitNormal = (Vector3){ 0, 0, 0 };
    if (tOut) *tOut = 0.0f;
    if (Vector3LengthSqr(dir) < 1e-8f) return false;

    Vector3 d = Vector3Normalize(dir);

    int x = (int)floorf(origin.x);
    int y = (int)floorf(origin.y);
    int z = (int)floorf(origin.z);

    int stepX = d.x > 0.0f ? 1 : (d.x < 0.0f ? -1 : 0);
    int stepY = d.y > 0.0f ? 1 : (d.y < 0.0f ? -1 : 0);
    int stepZ = d.z > 0.0f ? 1 : (d.z < 0.0f ? -1 : 0);

    /* 走到下一格邊界的 t 值與每格 t 增量 */
    const float INF = 1e30f;
    float tMaxX = d.x > 0.0f ? (x + 1 - origin.x) / d.x
                : d.x < 0.0f ? (x - origin.x) / d.x : INF;
    float tMaxY = d.y > 0.0f ? (y + 1 - origin.y) / d.y
                : d.y < 0.0f ? (y - origin.y) / d.y : INF;
    float tMaxZ = d.z > 0.0f ? (z + 1 - origin.z) / d.z
                : d.z < 0.0f ? (z - origin.z) / d.z : INF;
    float tDeltaX = d.x != 0.0f ? fabsf(1.0f / d.x) : INF;
    float tDeltaY = d.y != 0.0f ? fabsf(1.0f / d.y) : INF;
    float tDeltaZ = d.z != 0.0f ? fabsf(1.0f / d.z) : INF;

    Vector3 normal = { 0, 0, 0 };
    float t = 0.0f;

    /* 起點所在格不檢查（避免打到攝影機自身），從第一次跨界開始 */
    while (t <= maxDist) {
        if (tMaxX < tMaxY) {
            if (tMaxX < tMaxZ) {
                x += stepX; t = tMaxX; tMaxX += tDeltaX;
                normal = (Vector3){ -(float)stepX, 0, 0 };
            } else {
                z += stepZ; t = tMaxZ; tMaxZ += tDeltaZ;
                normal = (Vector3){ 0, 0, -(float)stepZ };
            }
        } else {
            if (tMaxY < tMaxZ) {
                y += stepY; t = tMaxY; tMaxY += tDeltaY;
                normal = (Vector3){ 0, -(float)stepY, 0 };
            } else {
                z += stepZ; t = tMaxZ; tMaxZ += tDeltaZ;
                normal = (Vector3){ 0, 0, -(float)stepZ };
            }
        }
        if (t > maxDist) break;

        u8 id = BlockWorld_Get(world, x, y, z);
        /* 僅 solid 方塊可被選取：水／ Lava 等流體穿透
         * （worldgen 引入流體後，避免選取／破壞水） */
        if (id != BLOCK_AIR && Blocks_GetDef(id)->solid) {
            if (hitBlock) *hitBlock = (BlockPos){ x, y, z };
            if (hitNormal) *hitNormal = normal;
            if (tOut) *tOut = t;
            return true;
        }
    }
    return false;
}

/* ============================================================
 * 物品欄快捷列
 *
 * 初始為空（全部 BLOCK_AIR／數量 0）；方塊由破壞收集、
 * 由放置消耗（接線於 core.c）。
 * ============================================================ */
void Inv_Init(Inventory *inv)
{
    memset(inv->slots, 0, sizeof(inv->slots));    /* BLOCK_AIR = 0 */
    memset(inv->counts, 0, sizeof(inv->counts));
    inv->selected = 0;
}

BlockID Inv_SelectedBlock(const Inventory *inv)
{
    return inv->slots[inv->selected];
}

int Inv_SelectedCount(const Inventory *inv)
{
    return inv->counts[inv->selected];
}

void Inv_AddBlock(Inventory *inv, BlockID id)
{
    if (id <= BLOCK_AIR || id >= BLOCK_ID_COUNT) return;

    /* 同類已存在：堆疊（達上限不再增加） */
    for (int i = 0; i < INV_SLOT_COUNT; i++) {
        if (inv->slots[i] == id && inv->counts[i] > 0) {
            if (inv->counts[i] < INV_STACK_MAX) inv->counts[i]++;
            return;
        }
    }
    /* 放入第一個空格 */
    for (int i = 0; i < INV_SLOT_COUNT; i++) {
        if (inv->counts[i] == 0) {
            inv->slots[i] = id;
            inv->counts[i] = 1;
            return;
        }
    }
    /* 物品欄已滿：丟棄 */
}

void Inv_ConsumeSelected(Inventory *inv)
{
    int i = inv->selected;
    if (inv->counts[i] <= 0) return;
    if (--inv->counts[i] <= 0) {
        inv->counts[i] = 0;
        inv->slots[i] = BLOCK_AIR;
    }
}