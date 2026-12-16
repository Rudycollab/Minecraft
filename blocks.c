/*
 * blocks.c - 方塊系統（feat/blocks）
 *
 * 實作 blocks.h：屬性表、Chunk 儲存、DDA 射線投射、物品欄。
 */
#include "blocks.h"
#include "raymath.h"
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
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
    [BLOCK_WATER]   = { "water",   {  50, 100, 200, 160 }, false, true,  false, true,  0.0f },
    [BLOCK_LAVA]    = { "lava",    { 255, 120,  20, 255 }, false, true,  false, true,  0.0f },
    [BLOCK_BEDROCK] = { "bedrock", {  60,  60,  60, 255 }, true,  false, true,  false, 0.0f },
    /* 動物掉落物：worldgen 不生成；羊毛可放置，肉／羽毛僅為物品 */
    [BLOCK_WOOL]    = { "wool",    { 240, 240, 240, 255 }, true,  false, false, true,  0.3f },
    [BLOCK_BEEF]    = { "beef",    { 200,  80,  80, 255 }, true,  false, false, false, 0.5f },
    [BLOCK_PORK]    = { "pork",    { 235, 150, 150, 255 }, true,  false, false, false, 0.5f },
    [BLOCK_FEATHER] = { "feather", { 250, 250, 250, 255 }, true,  false, false, false, 0.5f },
    /* 洞穴礦物（深層生成；可放置） */
    [BLOCK_COAL_ORE]    = { "coal_ore",    { 100, 100, 100, 255 }, true, false, false, true, 2.0f },
    [BLOCK_IRON_ORE]    = { "iron_ore",    { 150, 140, 130, 255 }, true, false, false, true, 2.5f },
    [BLOCK_GOLD_ORE]    = { "gold_ore",    { 200, 170,  80, 255 }, true, false, false, true, 2.5f },
    [BLOCK_DIAMOND_ORE] = { "diamond_ore", { 100, 200, 200, 255 }, true, false, false, true, 3.0f },
    /* 功能方塊（右鍵開啟合成／燒煉介面） */
    [BLOCK_CRAFTING_TABLE] = { "crafting_table", { 150, 110, 70, 255 }, true, false, false, true, 1.0f },
    [BLOCK_FURNACE]        = { "furnace",        {  90,  90,  90, 255 }, true, false, false, true, 1.5f },
    [BLOCK_TORCH]          = { "torch",          { 255, 200,  80, 255 }, false, true, false, true, 0.05f },
    /* 非方塊物品（僅物品欄／合成／燒煉產出） */
    [BLOCK_STICK]       = { "stick",       { 140, 100,  60, 255 }, true, false, false, false, 0.5f },
    [BLOCK_COAL]        = { "coal",        {  40,  40,  40, 255 }, true, false, false, false, 0.5f },
    [BLOCK_IRON_INGOT]  = { "iron_ingot",  { 220, 220, 220, 255 }, true, false, false, false, 0.5f },
    [BLOCK_GOLD_INGOT]  = { "gold_ingot",  { 250, 210,  90, 255 }, true, false, false, false, 0.5f },
    [BLOCK_DIAMOND]     = { "diamond",     { 110, 230, 230, 255 }, true, false, false, false, 0.5f },
    [BLOCK_COOKED_BEEF] = { "cooked_beef", { 160,  90,  50, 255 }, true, false, false, false, 0.5f },
    [BLOCK_COOKED_PORK] = { "cooked_pork", { 200, 130,  90, 255 }, true, false, false, false, 0.5f },
    /* 工具物品（選取時加快挖掘；不可放置） */
    [BLOCK_WOODEN_PICKAXE] = { "wooden_pickaxe", { 150, 110, 70, 255 }, true, false, false, false, 0.5f },
    [BLOCK_STONE_PICKAXE]  = { "stone_pickaxe",  { 140, 140, 140, 255 }, true, false, false, false, 0.5f },
    [BLOCK_IRON_PICKAXE]   = { "iron_pickaxe",   { 200, 200, 200, 255 }, true, false, false, false, 0.5f },
    [BLOCK_WOODEN_SHOVEL]  = { "wooden_shovel",  { 150, 110, 70, 255 }, true, false, false, false, 0.5f },
    [BLOCK_STONE_SHOVEL]   = { "stone_shovel",   { 140, 140, 140, 255 }, true, false, false, false, 0.5f },
    [BLOCK_IRON_SHOVEL]    = { "iron_shovel",    { 200, 200, 200, 255 }, true, false, false, false, 0.5f },
    /* 岩漿反應產物（水＋岩漿）：圓石＝水澆流動岩漿、黑曜石＝水澆岩漿源頭 */
    [BLOCK_COBBLESTONE] = { "cobblestone", { 112, 112, 112, 255 }, true, false, false, true, 2.0f },
    [BLOCK_OBSIDIAN]   = { "obsidian",   {  28,  20,  46, 255 }, true, false, false, true, 8.0f },
};

const BlockDef *Blocks_GetDef(BlockID id)
{
    if (id < 0 || id >= BLOCK_ID_COUNT) return &blockDefs[BLOCK_AIR];
    return &blockDefs[id];
}

Color Blocks_Color(BlockID id) { return Blocks_GetDef(id)->color; }

const char *Blocks_Name(BlockID id) { return Blocks_GetDef(id)->name; }

/* 破壞方塊的掉落物：煤礦掉煤炭、鑽石礦掉鑽石，其餘掉自身 */
BlockID Blocks_DropFor(BlockID id)
{
    switch (id) {
        case BLOCK_COAL_ORE:    return BLOCK_COAL;
        case BLOCK_DIAMOND_ORE: return BLOCK_DIAMOND;
        default:                return id;
    }
}

/* 工具判定 */
int Blocks_ToolTier(BlockID id)
{
    switch (id) {
        case BLOCK_WOODEN_PICKAXE: case BLOCK_WOODEN_SHOVEL: return 1;
        case BLOCK_STONE_PICKAXE:  case BLOCK_STONE_SHOVEL:  return 2;
        case BLOCK_IRON_PICKAXE:   case BLOCK_IRON_SHOVEL:   return 3;
        default: return 0;
    }
}

bool Blocks_IsPickaxe(BlockID id)
{
    return id == BLOCK_WOODEN_PICKAXE || id == BLOCK_STONE_PICKAXE ||
           id == BLOCK_IRON_PICKAXE;
}

bool Blocks_IsShovel(BlockID id)
{
    return id == BLOCK_WOODEN_SHOVEL || id == BLOCK_STONE_SHOVEL ||
           id == BLOCK_IRON_SHOVEL;
}

/* ============================================================
 * Chunk 儲存
 *
 * 結構：動態陣列保存已載入 chunk（遍歷用），另有開放定址雜湊表
 * 把 (cx,cz) 映射到陣列索引，使方塊讀寫為 O(1)。chunk 永不移除
 * 且表容量 ≥ 2×chunk 上限（負載 ≤ 1/2），故永不需重新雜湊。
 * ============================================================ */
typedef struct WorldChunk {
    int cx, cz;      /* chunk 座標 */
    Chunk chunk;     /* 16x16x256 = 64KB */
} WorldChunk;

/* chunk 數量上限：worldgen 為 9x9=81 個、存檔座標驗證最多
 * 13x13=169 個，預留充分探索空間；每 chunk 64KB，上限約 64MB。
 * 超過上限的寫入被忽略（同越界），防止損壞存檔或異常座標
 * 造成記憶體無限增長。 */
#define MC_MAX_CHUNKS 1024

/* 雜湊表槽數：開放定址、負載 ≤ 1/2（MC_MAX_CHUNKS ≤ 2048/2），
 * 因此填滿前永不需重新雜湊；槽值存 chunk 索引+1，0＝空槽 */
#define CHUNK_HASH_SLOTS 2048

struct BlockWorld {
    WorldChunk *chunks;
    int count;
    int cap;
    int *hash;               /* CHUNK_HASH_SLOTS 個槽（建立時配置） */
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

/* (cx,cz) 混合為雜湊值（整數混合，分佈均勻） */
static unsigned chunkHash(int cx, int cz)
{
    uint64_t k = ((uint64_t)(uint32_t)cx << 32) | (uint32_t)cz;
    k *= 0x9E3779B97F4A7C15ull;
    k ^= k >> 29;
    k *= 0xBF58476D1CE4E5B9ull;
    k ^= k >> 32;
    return (unsigned)k;
}

/* 雜湊查詢：回傳 (cx,cz) 對應的 chunk 索引，無則 -1 */
static int hashFind(const BlockWorld *world, int cx, int cz)
{
    if (!world->hash) return -1;
    unsigned h = chunkHash(cx, cz) & (CHUNK_HASH_SLOTS - 1u);
    for (;;) {
        int v = world->hash[h];
        if (v == 0) return -1;               /* 空槽：不存在 */
        const WorldChunk *c = &world->chunks[v - 1];
        if (c->cx == cx && c->cz == cz) return v - 1;
        h = (h + 1u) & (CHUNK_HASH_SLOTS - 1u);
    }
}

BlockWorld *BlockWorld_Create(void)
{
    BlockWorld *w = calloc(1, sizeof(BlockWorld));
    if (!w) return NULL;
    w->hash = calloc(CHUNK_HASH_SLOTS, sizeof(int));
    if (!w->hash) { free(w); return NULL; }
    return w;
}

void BlockWorld_Destroy(BlockWorld *world)
{
    if (!world) return;
    free(world->chunks);
    free(world->hash);
    free(world);
}

static const WorldChunk *findChunkAt(const BlockWorld *world, int cx, int cz)
{
    int idx = hashFind(world, cx, cz);
    return idx >= 0 ? &world->chunks[idx] : NULL;
}

/* 取得或建立 chunk（Set 用）；超過 chunk 上限回傳 NULL */
static WorldChunk *getOrCreateChunk(BlockWorld *world, int cx, int cz)
{
    int idx = hashFind(world, cx, cz);
    if (idx >= 0) return &world->chunks[idx];

    /* 上限檢查：拒絕超量的新 chunk（同越界處理） */
    if (world->count >= MC_MAX_CHUNKS) return NULL;

    if (world->count == world->cap) {
        int newCap = world->cap == 0 ? 8 : world->cap * 2;
        WorldChunk *nc = realloc(world->chunks,
                                 (size_t)newCap * sizeof(WorldChunk));
        if (!nc) return NULL;
        world->chunks = nc;
        world->cap = newCap;
    }
    WorldChunk *c = &world->chunks[world->count];
    c->cx = cx;
    c->cz = cz;
    memset(c->chunk.blocks, 0, sizeof(c->chunk.blocks)); /* 0 = AIR */

    /* 註冊進雜湊表：負載 ≤ 1/2 保證線性探測必找到空槽 */
    unsigned h = chunkHash(cx, cz) & (CHUNK_HASH_SLOTS - 1u);
    while (world->hash[h] != 0)
        h = (h + 1u) & (CHUNK_HASH_SLOTS - 1u);
    world->hash[h] = world->count + 1;
    world->count++;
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
 * 物品欄快捷列＋背包
 *
 * 快捷列初始為空（全部 BLOCK_AIR）；方塊種類由背包畫面指派，
 * 數量統一記錄於背包（接線於 core.c）。
 * ============================================================ */
void Inv_Init(Inventory *inv)
{
    memset(inv->slots, 0, sizeof(inv->slots));    /* BLOCK_AIR = 0 */
    inv->selected = 0;
}

BlockID Inv_SelectedBlock(const Inventory *inv)
{
    return inv->slots[inv->selected];
}

void Backpack_Init(Backpack *bp)
{
    memset(bp->counts, 0, sizeof(bp->counts));
}

int Backpack_Count(const Backpack *bp, BlockID id)
{
    if (id <= BLOCK_AIR || id >= BLOCK_ID_COUNT) return 0;
    return bp->counts[id];
}

bool Backpack_Add(Backpack *bp, BlockID id)
{
    if (id <= BLOCK_AIR || id >= BLOCK_ID_COUNT) return false;
    if (bp->counts[id] < INT_MAX) bp->counts[id]++;
    return true;
}

bool Backpack_Consume(Backpack *bp, BlockID id)
{
    if (id <= BLOCK_AIR || id >= BLOCK_ID_COUNT) return false;
    if (bp->counts[id] <= 0) return false;
    bp->counts[id]--;
    return true;
}

/* ---- 合成／燒煉用批量操作 ---- */

int Backpack_Remove(Backpack *bp, BlockID id, int count)
{
    if (id <= BLOCK_AIR || id >= BLOCK_ID_COUNT) return 0;
    if (bp->counts[id] < count) return 0;    /* 不足則不消耗任何東西 */
    bp->counts[id] -= count;
    return count;
}

int Backpack_AddMany(Backpack *bp, BlockID id, int count)
{
    if (id <= BLOCK_AIR || id >= BLOCK_ID_COUNT) return 0;
    int room = INT_MAX - bp->counts[id];
    int added = count < room ? count : room;
    bp->counts[id] += added;
    return added;
}