/*
 * fluid.c - 流體模擬實作（feat/fluid + feat/lava）
 *
 * 設計：
 *   - 水位 1..8（8=源頭）：源頭向下流動並水平擴散；
 *     擴散時水位遞減（-1），水位 1 不再水平擴散。
 *   - 岩漿共用同一套水位機制，但擴散距離較短（1..4，4=源頭），
 *     且新產生的岩漿格需等待冷卻幀數（cooldown）才繼續流動，
 *     流速比水慢。
 *   - 水向下流動時水位不變（源頭保持源頭，持續補注）。
 *   - 移除：水位 < 源頭且相鄰無更高水位 → 消失（退水級聯）。
 *   - 水＋岩漿反應：岩漿相鄰水時轉化為圓石（流動中岩漿）或
 *     黑曜石（岩漿源頭）；水本身不受影響。
 *   - 點燃：可燃方塊（木頭／樹葉／羊毛）相鄰岩漿時進入燃燒
 *     倒數，倒數結束方塊消失（無掉落物）。
 *   - 事件驅動工作清單：只處理受影響的流體，每幀有限預算。
 *   - 水位儲存：雜湊表（chaining），key 為打包座標。
 *   - 只在已生成世界範圍內流動，避免創造邊界外 chunk。
 */
#include "fluid.h"
#include <stdlib.h>
#include <string.h>

#define FLUID_HASH_SIZE  8192u   /* 2 的冪 */
#define FLUID_MAX_LEVEL  8
#define LAVA_MAX_LEVEL   4
#define LAVA_FLOW_TICKS  3       /* 新岩漿格延遲處理幀數（流速較慢） */
#define BURN_TICKS       90      /* 燃燒倒數幀數（約 1.5 秒 @60fps） */
#define FLUID_MAX_BURNS  256     /* 同時燃燒方塊上限 */
#define FLUID_BUDGET     1500    /* 每幀最多處理儲存格數 */

/* ============================================================
 * 座標打包（x,z：21 位元含偏移；y：10 位元）
 * ============================================================ */
static u64 PackPos(int x, int y, int z)
{
    u64 ux = (u64)(x + (1 << 20));
    u64 uz = (u64)(z + (1 << 20));
    return ux | ((u64)y << 21) | (uz << 31);
}

static void UnpackPos(u64 key, int *x, int *y, int *z)
{
    *x = (int)(key & ((1u << 21) - 1u)) - (1 << 20);
    *y = (int)((key >> 21) & ((1u << 10) - 1u));
    *z = (int)((key >> 31) & ((1u << 21) - 1u)) - (1 << 20);
}

/* ============================================================
 * 雜湊表節點
 * ============================================================ */
typedef struct FluidEntry {
    u64 key;
    u8  level;
    u8  cooldown;    /* >0：尚不處理，每幀遞減（岩漿流速用） */
    bool queued;
    struct FluidEntry *next;
} FluidEntry;

/* 燃燒中的方塊（岩漿點燃；倒數結束消失） */
typedef struct BurnCell {
    int  x, y, z;
    int  ticks;
    bool active;
} BurnCell;

struct Fluid {
    FluidEntry *table[FLUID_HASH_SIZE];
    u64 *work;          /* 工作清單（key 陣列） */
    int  workCount;
    int  workCap;
    BurnCell burns[FLUID_MAX_BURNS];
};

static u32 HashKey(u64 key)
{
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdULL;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ULL;
    key ^= key >> 33;
    return (u32)(key & (FLUID_HASH_SIZE - 1u));
}

/* 尋找（或建立）key 對應的節點；create=false 時找不到回 NULL */
static FluidEntry *FindEntry(Fluid *f, u64 key, bool create)
{
    u32 h = HashKey(key);
    for (FluidEntry *e = f->table[h]; e; e = e->next) {
        if (e->key == key) return e;
    }
    if (!create) return NULL;

    FluidEntry *e = calloc(1, sizeof(FluidEntry));
    if (!e) return NULL;
    e->key = key;
    e->next = f->table[h];
    f->table[h] = e;
    return e;
}

/* 取得水位（無記錄回 0） */
static u8 GetLevel(Fluid *f, u64 key)
{
    FluidEntry *e = FindEntry(f, key, false);
    return e ? e->level : 0;
}

/* 加入工作清單（避免重複） */
static void Enqueue(Fluid *f, FluidEntry *e)
{
    if (e->queued) return;
    if (f->workCount >= f->workCap) {
        int nc = f->workCap > 0 ? f->workCap * 2 : 256;
        u64 *nw = realloc(f->work, (size_t)nc * sizeof(u64));
        if (!nw) return;   /* OOM：保留舊緩衝，不標記已排程（可稍後重試） */
        f->work = nw;
        f->workCap = nc;
    }
    e->queued = true;
    f->work[f->workCount++] = e->key;
}

/* 自雜湊表移除節點並釋放（流體消失時回收，避免節點無限累積） */
static void RemoveEntry(Fluid *f, u64 key)
{
    u32 h = HashKey(key);
    FluidEntry *prev = NULL;
    for (FluidEntry *e = f->table[h]; e; prev = e, e = e->next) {
        if (e->key == key) {
            if (prev) prev->next = e->next;
            else      f->table[h] = e->next;
            free(e);
            return;
        }
    }
}

/* ============================================================
 * 生命週期
 * ============================================================ */
Fluid *Fluid_Create(void)
{
    Fluid *f = calloc(1, sizeof(Fluid));
    return f;
}

void Fluid_Destroy(Fluid *f)
{
    if (!f) return;
    for (u32 i = 0; i < FLUID_HASH_SIZE; i++) {
        FluidEntry *e = f->table[i];
        while (e) {
            FluidEntry *next = e->next;
            free(e);
            e = next;
        }
    }
    free(f->work);
    free(f);
}

/* ============================================================
 * 通知：方塊變動後喚醒附近的流體
 * ============================================================ */
static const int DIRS[6][3] = {
    { 1, 0, 0}, {-1, 0, 0},
    { 0, 1, 0}, { 0, -1, 0},
    { 0, 0, 1}, { 0, 0,-1},
};

/* 流體的最大水位（源頭）：水 8、岩漿 4 */
static u8 MaxLevelFor(u8 fluidId)
{
    return fluidId == BLOCK_LAVA ? LAVA_MAX_LEVEL : FLUID_MAX_LEVEL;
}

void Fluid_Notify(Fluid *f, BlockWorld *world, int x, int y, int z)
{
    if (!f || !world) return;

    /* 檢查變動格自身＋6  neighbors：是水或岩漿就喚醒（無水位記錄者視為源頭） */
    for (int i = -1; i < 6; i++) {
        int nx = x, ny = y, nz = z;
        if (i >= 0) { nx += DIRS[i][0]; ny += DIRS[i][1]; nz += DIRS[i][2]; }
        if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;

        u8 id = BlockWorld_Get(world, nx, ny, nz);
        if (id != BLOCK_WATER && id != BLOCK_LAVA) continue;

        u64 key = PackPos(nx, ny, nz);
        FluidEntry *e = FindEntry(f, key, true);
        if (!e) continue;
        if (e->level == 0) e->level = MaxLevelFor(id);  /* 既有水池／岩漿湖視為源頭 */
        Enqueue(f, e);
    }
}

/* ============================================================
 * 燃燒（岩漿點燃可燃方塊）
 * ============================================================ */

/* 可燃方塊：木頭、樹葉、羊毛 */
static bool IsFlammable(u8 id)
{
    return id == BLOCK_WOOD || id == BLOCK_LEAVES || id == BLOCK_WOOL;
}

/* 排程燃燒：同一格不重複排程；燒錄已滿時放棄（極端情況） */
static void ScheduleBurn(Fluid *f, int x, int y, int z)
{
    for (int i = 0; i < FLUID_MAX_BURNS; i++) {
        BurnCell *b = &f->burns[i];
        if (b->active && b->x == x && b->y == y && b->z == z) return;
    }
    for (int i = 0; i < FLUID_MAX_BURNS; i++) {
        if (!f->burns[i].active) {
            f->burns[i].x = x; f->burns[i].y = y; f->burns[i].z = z;
            f->burns[i].ticks = BURN_TICKS;
            f->burns[i].active = true;
            return;
        }
    }
}

/* 每幀推進燃燒倒數；歸零時移除方塊（若仍是可燃方塊） */
static void UpdateBurns(Fluid *f, BlockWorld *world, Rendering *renderer)
{
    for (int i = 0; i < FLUID_MAX_BURNS; i++) {
        BurnCell *b = &f->burns[i];
        if (!b->active) continue;
        if (--b->ticks > 0) continue;
        b->active = false;
        u8 id = BlockWorld_Get(world, b->x, b->y, b->z);
        if (!IsFlammable(id)) continue;   /* 已被移除／替換：靜默結束 */
        BlockWorld_Set(world, b->x, b->y, b->z, BLOCK_AIR);
        if (renderer) Rendering_MarkDirty(renderer, b->x, b->z);
        /* 喚醒相鄰流體：燃燒消失可能觸發退水／岩漿流入 */
        for (int j = 0; j < 6; j++) {
            int nx = b->x + DIRS[j][0], ny = b->y + DIRS[j][1], nz = b->z + DIRS[j][2];
            if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;
            u8 nid = BlockWorld_Get(world, nx, ny, nz);
            if (nid != BLOCK_WATER && nid != BLOCK_LAVA) continue;
            FluidEntry *ne = FindEntry(f, PackPos(nx, ny, nz), false);
            if (ne) Enqueue(f, ne);
        }
    }
}

/* ============================================================
 * 模擬：處理工作清單
 * ============================================================ */

/* 世界邊界：只在已生成的 chunk 內模擬，避免流體創造邊界外的 chunk */
#define FLUID_MIN_BLOCK  (-MC_WORLD_RADIUS * MC_CHUNK_SIZE)
#define FLUID_MAX_BLOCK  ((MC_WORLD_RADIUS + 1) * MC_CHUNK_SIZE - 1)

static bool InWorldBounds(int x, int z)
{
    return x >= FLUID_MIN_BLOCK && x <= FLUID_MAX_BLOCK &&
           z >= FLUID_MIN_BLOCK && z <= FLUID_MAX_BLOCK;
}

/* 相鄰是否有更高水位的同種流體（用於移除判斷） */
static bool HasHigherNeighbor(Fluid *f, BlockWorld *world, int x, int y, int z,
                              u8 level, u8 fluidId)
{
    for (int i = 0; i < 6; i++) {
        int nx = x + DIRS[i][0], ny = y + DIRS[i][1], nz = z + DIRS[i][2];
        if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;
        if (BlockWorld_Get(world, nx, ny, nz) != fluidId) continue;
        u8 nl = GetLevel(f, PackPos(nx, ny, nz));
        if (nl > level) return true;
    }
    return false;
}

/* 是否有空氣相鄰（用於源頭持續流動判斷） */
static bool HasAirNeighbor(BlockWorld *world, int x, int y, int z)
{
    for (int i = 0; i < 6; i++) {
        int nx = x + DIRS[i][0], ny = y + DIRS[i][1], nz = z + DIRS[i][2];
        if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;
        if (!InWorldBounds(nx, nz)) continue;
        if (BlockWorld_Get(world, nx, ny, nz) == BLOCK_AIR) return true;
    }
    return false;
}

/* 放置流體格並登記水位（岩漿另設冷卻，流速較慢） */
static void SpawnFluid(Fluid *f, BlockWorld *world,
                       int x, int y, int z, u8 fluidId, u8 level)
{
    BlockWorld_Set(world, x, y, z, fluidId);
    u64 key = PackPos(x, y, z);
    FluidEntry *e = FindEntry(f, key, true);
    if (!e) return;
    e->level = level;
    e->cooldown = (fluidId == BLOCK_LAVA) ? LAVA_FLOW_TICKS : 0;
}

/* 喚醒已有記錄的相鄰流體（流體消失／轉化後呼叫） */
static void WakeFluidNeighbors(Fluid *f, BlockWorld *world, int x, int y, int z)
{
    for (int i = 0; i < 6; i++) {
        int nx = x + DIRS[i][0], ny = y + DIRS[i][1], nz = z + DIRS[i][2];
        if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;
        u8 id = BlockWorld_Get(world, nx, ny, nz);
        if (id != BLOCK_WATER && id != BLOCK_LAVA) continue;
        FluidEntry *ne = FindEntry(f, PackPos(nx, ny, nz), false);
        if (ne) Enqueue(f, ne);
    }
}

void Fluid_Update(Fluid *f, BlockWorld *world, Rendering *renderer)
{
    if (!f || !world) return;

    int processed = 0;
    int head = 0;

    while (head < f->workCount && processed < FLUID_BUDGET) {
        u64 key = f->work[head++];
        processed++;

        FluidEntry *e = FindEntry(f, key, false);
        if (!e) continue;
        e->queued = false;

        int x, y, z;
        UnpackPos(key, &x, &y, &z);
        if (y < 0 || y >= MC_CHUNK_HEIGHT) continue;
        if (!InWorldBounds(x, z)) continue;

        u8 fluidId = BlockWorld_Get(world, x, y, z);
        /* 該格已不是流體（被覆蓋／移除／轉化）→ 回收節點並跳過。
         * 不可只把 level 歸零：殘留的 level-0 節點之後會被誤判為源頭。 */
        if (fluidId != BLOCK_WATER && fluidId != BLOCK_LAVA) {
            RemoveEntry(f, key);
            continue;
        }

        bool isLava = (fluidId == BLOCK_LAVA);

        /* 岩漿冷卻：尚未到期則遞減後重新排入（流速較慢） */
        if (isLava && e->cooldown > 0) {
            e->cooldown--;
            Enqueue(f, e);
            continue;
        }

        u8 maxLevel = MaxLevelFor(fluidId);
        u8 level = e->level;
        if (level == 0) level = maxLevel;  /* 防禦性：無記錄視為源頭 */

        if (isLava) {
            /* --- 0a. 水＋岩漿反應：相鄰水 → 圓石（流動岩漿）／黑曜石（源頭） --- */
            bool wet = false;
            for (int i = 0; i < 6; i++) {
                int nx = x + DIRS[i][0], ny = y + DIRS[i][1], nz = z + DIRS[i][2];
                if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;
                if (BlockWorld_Get(world, nx, ny, nz) == BLOCK_WATER) { wet = true; break; }
            }
            if (wet) {
                BlockWorld_Set(world, x, y, z,
                               level == LAVA_MAX_LEVEL ? BLOCK_OBSIDIAN : BLOCK_COBBLESTONE);
                RemoveEntry(f, key);
                if (renderer) Rendering_MarkDirty(renderer, x, z);
                WakeFluidNeighbors(f, world, x, y, z);
                continue;
            }

            /* --- 0b. 點燃：相鄰可燃方塊進入燃燒倒數 --- */
            for (int i = 0; i < 6; i++) {
                int nx = x + DIRS[i][0], ny = y + DIRS[i][1], nz = z + DIRS[i][2];
                if (ny < 0 || ny >= MC_CHUNK_HEIGHT) continue;
                if (IsFlammable(BlockWorld_Get(world, nx, ny, nz)))
                    ScheduleBurn(f, nx, ny, nz);
            }
        }

        /* --- 1. 向下流動（水位不變，源頭保持源頭） --- */
        if (y - 1 >= 0 && BlockWorld_Get(world, x, y - 1, z) == BLOCK_AIR) {
            SpawnFluid(f, world, x, y - 1, z, fluidId, level);
            if (renderer) Rendering_MarkDirty(renderer, x, z);
            FluidEntry *below = FindEntry(f, PackPos(x, y - 1, z), true);
            if (below) Enqueue(f, below);
            /* 源頭持續流動：若仍有空氣相鄰，重新排入自己（下幀水平擴散） */
            if (level == maxLevel && HasAirNeighbor(world, x, y, z))
                Enqueue(f, e);
            continue;
        }

        /* --- 2. 移除：水位 < 源頭且無更高水位相鄰 → 消失（退水級聯） ---
         * 必須在水平擴散之前檢查，否則流體會回填缺口而無法退去 */
        if (level < maxLevel && !HasHigherNeighbor(f, world, x, y, z, level, fluidId)) {
            BlockWorld_Set(world, x, y, z, BLOCK_AIR);
            RemoveEntry(f, key);   /* 流體已消失：回收節點，避免殘留 level-0 被誤判為源頭 */
            if (renderer) Rendering_MarkDirty(renderer, x, z);
            /* 喚醒相鄰流體：它們可能因此失去更高水位相鄰而需退水 */
            WakeFluidNeighbors(f, world, x, y, z);
            continue;
        }

        /* --- 3. 水平擴散（水位 > 1 時向四方向擴散，水位 -1） --- */
        if (level > 1) {
            static const int DX[4] = { 1, -1, 0, 0 };
            static const int DZ[4] = { 0, 0, 1, -1 };
            for (int i = 0; i < 4; i++) {
                int nx = x + DX[i], nz = z + DZ[i];
                if (!InWorldBounds(nx, nz)) continue;
                if (BlockWorld_Get(world, nx, y, nz) == BLOCK_AIR) {
                    SpawnFluid(f, world, nx, y, nz, fluidId, (u8)(level - 1));
                    if (renderer) Rendering_MarkDirty(renderer, nx, nz);
                    FluidEntry *ne = FindEntry(f, PackPos(nx, y, nz), true);
                    if (ne) Enqueue(f, ne);
                }
            }
        }
    }

    /* 移除已處理的工作清單項目 */
    if (head > 0) {
        int remain = f->workCount - head;
        if (remain > 0) memmove(f->work, f->work + head, (size_t)remain * sizeof(u64));
        f->workCount = remain;
    }

    UpdateBurns(f, world, renderer);
}