/*
 * fluids.c - 流體擴散與流體墜落實作（fix/block-interaction）
 *
 * 實作要點：
 *   - 註冊表：動態陣列 {x,y,z,type,dist}，上限 FLUIDS_MAX_ENTRIES；
 *     滿表時停止擴散（防止失控蔓延吃記憶體）
 *   - 延遲驗證：每輪擴散前移除格內已非對應流體的條目
 *     （玩家破壞／替換後自動失效，破壞方塊不需特別通知）
 *   - 兩階段擴散：先收集目標（每格水平四向各取 1 格 AIR），再套用；
 *     套用時重查 AIR 避免同輪連鎖擴散與重複寫入；四周皆空時
 *     一輪最多 +4 格。垂直方向不屬擴散，由墜落系統處理
 *   - 水／岩漿獨立計時：各自累積，間隔到期減去間隔並執行該流體
 *     的一輪擴散（while 處理長幀間距的多輪補償）；水無距離上限，
 *     岩漿以 FLUID_LAVA_MAX_DIST 限幅
 *   - 流體墜落：追蹤中的流體格下方為 AIR 時，每 FLUID_FALL_INTERVAL
 *     秒下落 1 格（下方為固體或流體即停）；固體方塊的墜落由
 *     falling.c 負責
 *   - 源註冊：Fluids_ScanWorld 以重生成地形為參考，只註冊與地形
 *     不同的流體格（玩家動作造成的流體）；自然海水不擴散
 */
#include "fluids.h"
#include "worldgen.h"
#include <stdlib.h>
#include <limits.h>

/* 可追蹤流體格上限 */
#define FLUIDS_MAX_ENTRIES 8192

typedef struct {
    int x, y, z;
    BlockID type;  /* BLOCK_WATER / BLOCK_LAVA */
    int dist;      /* 距源距離：0=源，擴散格繼承 +1 */
} FluidEntry;

/* 單輪目標（收集階段產生，套用階段執行）；
 * 擴散與墜落共用：dist 為父格 dist+1（墜落時沿用原 dist） */
typedef struct {
    int x, y, z;
    int dist;
    BlockID type;   /* 寫入的流體種類 */
} FluidTarget;

struct Fluids {
    FluidEntry  *entries;
    int          count;
    int          cap;
    FluidTarget *targets;   /* 收集階段緩衝（跨輪重用，避免頻繁配置） */
    int          tcount;
    int          tcap;
    float        waterTimer;   /* 水計時器（秒） */
    float        lavaTimer;    /* 岩漿計時器（秒） */
    float        fallTimer;    /* 流體墜落計時器（秒） */
};

/* 擴散方向：水平四向；垂直位移由墜落系統負責，永不向上 */
static const int FLUID_DIRS[4][3] = {
    { 1,  0,  0},
    {-1,  0,  0},
    { 0,  0,  1},
    { 0,  0, -1},
};

Fluids *Fluids_Create(void)
{
    return calloc(1, sizeof(Fluids));
}

void Fluids_Destroy(Fluids *f)
{
    if (!f) return;
    free(f->entries);
    free(f->targets);
    free(f);
}

/* ============================================================
 * 註冊表內部
 * ============================================================ */

/* 座標是否已有條目（去重用）；回傳索引或 -1 */
static int FindEntry(const Fluids *f, int x, int y, int z)
{
    for (int i = 0; i < f->count; i++) {
        const FluidEntry *e = &f->entries[i];
        if (e->x == x && e->y == y && e->z == z) return i;
    }
    return -1;
}

/* 新增條目；滿表或配置失敗回 false */
static bool AddEntry(Fluids *f, int x, int y, int z, BlockID type, int dist)
{
    if (f->count >= FLUIDS_MAX_ENTRIES) return false;
    if (f->count == f->cap) {
        int nc = f->cap == 0 ? 256 : f->cap * 2;
        FluidEntry *ne = realloc(f->entries, (size_t)nc * sizeof(FluidEntry));
        if (!ne) return false;
        f->entries = ne;
        f->cap = nc;
    }
    FluidEntry *e = &f->entries[f->count++];
    e->x = x; e->y = y; e->z = z;
    e->type = type; e->dist = dist;
    return true;
}

/* 移除格內已非對應流體的條目（玩家破壞／替換後自動失效）；
 * 以交換移除維持(compact)，順序無關（計時器是全域的） */
static void PruneStale(Fluids *f, const BlockWorld *world)
{
    int i = 0;
    while (i < f->count) {
        FluidEntry *e = &f->entries[i];
        if (BlockWorld_Get(world, e->x, e->y, e->z) != e->type) {
            f->entries[i] = f->entries[--f->count];
        } else {
            i++;
        }
    }
}

/* 註冊玩家剛放置的流體格為源（dist 0）；
 * 同座標已有條目時提升為源；非水／岩漿忽略 */
void Fluids_RegisterSource(Fluids *f, int x, int y, int z, u8 type)
{
    if (type != BLOCK_WATER && type != BLOCK_LAVA) return;
    int idx = FindEntry(f, x, y, z);
    if (idx >= 0) {
        f->entries[idx].type = (BlockID)type;
        f->entries[idx].dist = 0;
        return;
    }
    AddEntry(f, x, y, z, (BlockID)type, 0);
}

/* 掃描世界，註冊玩家放置的流體為源（dist 0）：
 * 以重生成地形為參考，流體格與參考不同者才算玩家動作造成。
 * 於世界資料定案後（新建立或讀檔完成）呼叫 */
void Fluids_ScanWorld(Fluids *f, const BlockWorld *world)
{
    int n = BlockWorld_ChunkCount(world);
    if (n == 0) return;

    /* 已載入 chunk 範圍（參考地形regen 用） */
    int minCX = INT_MAX, maxCX = INT_MIN;
    int minCZ = INT_MAX, maxCZ = INT_MIN;
    for (int i = 0; i < n; i++) {
        int cx, cz;
        BlockWorld_ChunkCoord(world, i, &cx, &cz);
        if (cx < minCX) minCX = cx;
        if (cx > maxCX) maxCX = cx;
        if (cz < minCZ) minCZ = cz;
        if (cz > maxCZ) maxCZ = cz;
    }

    /* 重生成 worldgen 參考地形（獨立暫態世界，用後銷毀） */
    BlockWorld *ref = BlockWorld_Create();
    if (!ref) return;
    WorldGen_Generate(ref, minCX, maxCX, minCZ, maxCZ);

    /* 遍歷已載入 chunk，與參考不同的流體格註冊為源 */
    for (int i = 0; i < n; i++) {
        int cx, cz;
        BlockWorld_ChunkCoord(world, i, &cx, &cz);
        const Chunk *chunk = BlockWorld_Chunk(world, i);
        if (!chunk) continue;
        int baseX = cx * MC_CHUNK_SIZE;
        int baseZ = cz * MC_CHUNK_SIZE;
        for (int y = 0; y < MC_CHUNK_HEIGHT; y++) {
            for (int lz = 0; lz < MC_CHUNK_SIZE; lz++) {
                for (int lx = 0; lx < MC_CHUNK_SIZE; lx++) {
                    u8 id = Chunk_Get(chunk, lx, y, lz);
                    if (id != BLOCK_WATER && id != BLOCK_LAVA) continue;
                    if (id == BlockWorld_Get(ref, baseX + lx, y, baseZ + lz))
                        continue;   /* 與地形相同：自然流體，不擴散 */
                    AddEntry(f, baseX + lx, y, baseZ + lz,
                             (BlockID)id, 0);
                }
            }
        }
    }
    BlockWorld_Destroy(ref);
}

/* ============================================================
 * 擴散核心
 * ============================================================ */

/* 收集階段：對指定流體類、dist 未達上限的每格，水平四向各取
 * 1 個 AIR 格列為目標（同輪不連鎖：只讀不寫）；maxDist 可傳
 * INT_MAX 表示無上限（水） */
static void CollectTargets(Fluids *f, const BlockWorld *world,
                           BlockID type, int maxDist)
{
    f->tcount = 0;
    for (int i = 0; i < f->count; i++) {
        const FluidEntry *e = &f->entries[i];
        if (e->type != type || e->dist >= maxDist) continue;
        for (int d = 0; d < 4; d++) {
            int tx = e->x + FLUID_DIRS[d][0];
            int ty = e->y + FLUID_DIRS[d][1];
            int tz = e->z + FLUID_DIRS[d][2];
            if (BlockWorld_Get(world, tx, ty, tz) != BLOCK_AIR) continue;
            if (FindEntry(f, tx, ty, tz) >= 0) continue;  /* 已追蹤 */
            /* 目標緩衝不足時擴張 */
            if (f->tcount == f->tcap) {
                int nc = f->tcap == 0 ? 256 : f->tcap * 2;
                FluidTarget *nt = realloc(f->targets,
                                          (size_t)nc * sizeof(FluidTarget));
                if (!nt) return;
                f->targets = nt;
                f->tcap = nc;
            }
            FluidTarget *t = &f->targets[f->tcount++];
            t->x = tx; t->y = ty; t->z = tz;
            t->dist = e->dist + 1;
            t->type = type;
        }
    }
}

/* 套用階段：重查 AIR 後寫入並通知呼叫端；
 * 越界格 Set 被忽略、Get 仍回 AIR，寫後驗證失敗即跳過 */
static void ApplyTargets(Fluids *f, BlockWorld *world,
                         Fluids_ChangeFn onChange, void *ctx)
{
    for (int i = 0; i < f->tcount; i++) {
        FluidTarget *t = &f->targets[i];
        if (BlockWorld_Get(world, t->x, t->y, t->z) != BLOCK_AIR) continue;
        BlockWorld_Set(world, t->x, t->y, t->z, t->type);
        if (BlockWorld_Get(world, t->x, t->y, t->z) != t->type) continue; /* 越界 */
        if (onChange) onChange(ctx, t->x, t->y, t->z);
        AddEntry(f, t->x, t->y, t->z, t->type, t->dist);
    }
    f->tcount = 0;
}

/* 墜落收集：下方為 AIR 的流體格列為目標（只讀不寫，避免條目
 * 順序造成的同輪連鎖；來源格+(0,-1,0) 為單射映射，目標互不重複，
 * 且不會落在其他條目的來源格上——正上方的格因下方是流體而不會
 * 被收集）。y<0（世界底）不掉 */
static void CollectFallTargets(Fluids *f, const BlockWorld *world)
{
    f->tcount = 0;
    for (int i = 0; i < f->count; i++) {
        const FluidEntry *e = &f->entries[i];
        int ty = e->y - 1;
        if (ty < 0) continue;
        if (BlockWorld_Get(world, e->x, ty, e->z) != BLOCK_AIR) continue;
        if (f->tcount == f->tcap) {
            int nc = f->tcap == 0 ? 256 : f->tcap * 2;
            FluidTarget *nt = realloc(f->targets,
                                      (size_t)nc * sizeof(FluidTarget));
            if (!nt) return;
            f->targets = nt;
            f->tcap = nc;
        }
        FluidTarget *t = &f->targets[f->tcount++];
        t->x = e->x; t->y = ty; t->z = e->z;
        t->dist = e->dist;
        t->type = e->type;
    }
}

/* 墜落套用：重查目標仍為 AIR 後搬移（先寫目標、後清來源，
 * 寫後驗證防越界），來源條目座標就地更新，dist 不變 */
static void ApplyFallTargets(Fluids *f, BlockWorld *world,
                             Fluids_ChangeFn onChange, void *ctx)
{
    for (int i = 0; i < f->tcount; i++) {
        FluidTarget *t = &f->targets[i];
        int sy = t->y + 1;   /* 來源格 */
        if (BlockWorld_Get(world, t->x, t->y, t->z) != BLOCK_AIR) continue;
        BlockWorld_Set(world, t->x, t->y, t->z, t->type);
        if (BlockWorld_Get(world, t->x, t->y, t->z) != t->type) continue; /* 越界 */
        BlockWorld_Set(world, t->x, sy, t->z, BLOCK_AIR);
        if (onChange) {
            onChange(ctx, t->x, t->y, t->z);
            onChange(ctx, t->x, sy, t->z);
        }
        int idx = FindEntry(f, t->x, sy, t->z);
        if (idx >= 0) {
            f->entries[idx].y = t->y;
        } else {
            /* 條目已失效（理論上不發生）：重新註冊於新位置 */
            AddEntry(f, t->x, t->y, t->z, t->type, t->dist);
        }
    }
    f->tcount = 0;
}

/* 單一流體的一輪擴散：收集 -> 套用 */
static void SpreadStep(Fluids *f, BlockWorld *world, BlockID type,
                       int maxDist, Fluids_ChangeFn onChange, void *ctx)
{
    CollectTargets(f, world, type, maxDist);
    ApplyTargets(f, world, onChange, ctx);
}

void Fluids_Update(Fluids *f, BlockWorld *world, float dt,
                   Fluids_ChangeFn onChange, void *ctx)
{
    if (!f || !world) return;

    PruneStale(f, world);

    /* 水／岩漿各自獨立計時；while 補償長幀間距的多輪擴散。
     * 水無距離上限（INT_MAX）；岩漿以 FLUID_LAVA_MAX_DIST 限幅 */
    f->waterTimer += dt;
    f->lavaTimer  += dt;
    f->fallTimer  += dt;

    while (f->waterTimer >= FLUID_WATER_INTERVAL) {
        f->waterTimer -= FLUID_WATER_INTERVAL;
        SpreadStep(f, world, BLOCK_WATER, INT_MAX, onChange, ctx);
    }
    while (f->lavaTimer >= FLUID_LAVA_INTERVAL) {
        f->lavaTimer -= FLUID_LAVA_INTERVAL;
        SpreadStep(f, world, BLOCK_LAVA, FLUID_LAVA_MAX_DIST,
                   onChange, ctx);
    }
    /* 流體墜落：獨立計時，與擴散不同步 */
    while (f->fallTimer >= FLUID_FALL_INTERVAL) {
        f->fallTimer -= FLUID_FALL_INTERVAL;
        CollectFallTargets(f, world);
        ApplyFallTargets(f, world, onChange, ctx);
    }
}