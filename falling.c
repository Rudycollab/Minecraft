/*
 * falling.c - 固體方塊墜落實作（fix/block-interaction）
 *
 * 實作要點：
 *   - 註冊表：動態陣列 {x,y,z,type}，上限 FALLING_MAX_ENTRIES；
 *     延遲驗證：每輪前移除格內已非對應方塊的條目（玩家破壞後
 *     自動失效）
 *   - 事件觸發：Falling_Notice 只在玩家破壞／放置後被呼叫，
 *     天然地形與世界生成的懸空結構不受影響
 *   - 單趟迴圈：每條目每輪最多下落 1 格；搬移後讓出的格上方
 *     若為可墜落固體且尚未註冊，續行註冊（直向連鎖）；新註冊
 *     條目若在本趟後續被處理，因下方已讓出為 AIR 而同趟跟隨
 *     下落（整列一起沉）
 *   - 著地：下方變為非 AIR（固體或流體）即自註冊表移除，
 *     方塊留在原地；世界底（y<0）視為著地
 *   - 越界保護：寫後驗證（Get 確認），失敗即跳過不搬移
 */
#include "falling.h"
#include <stdlib.h>

typedef struct {
    int x, y, z;
    BlockID type;
} FallEntry;

struct Falling {
    FallEntry *entries;
    int        count;
    int        cap;
    float      timer;   /* 下落計時器（秒） */
};

Falling *Falling_Create(void)
{
    return calloc(1, sizeof(Falling));
}

void Falling_Destroy(Falling *f)
{
    if (!f) return;
    free(f->entries);
    free(f);
}

/* 可墜落固體：solid 且非 indestructible（基岩排除） */
static bool IsFallingSolid(u8 id)
{
    const BlockDef *def = Blocks_GetDef((BlockID)id);
    return def->solid && !def->indestructible;
}

/* 座標是否已有條目（去重用）；回傳索引或 -1 */
static int FindEntry(const Falling *f, int x, int y, int z)
{
    for (int i = 0; i < f->count; i++) {
        const FallEntry *e = &f->entries[i];
        if (e->x == x && e->y == y && e->z == z) return i;
    }
    return -1;
}

/* 新增條目（呼叫端負責去重）；滿表或配置失敗回 false */
static bool AddEntry(Falling *f, int x, int y, int z, BlockID type)
{
    if (f->count >= FALLING_MAX_ENTRIES) return false;
    if (f->count == f->cap) {
        int nc = f->cap == 0 ? 128 : f->cap * 2;
        FallEntry *ne = realloc(f->entries, (size_t)nc * sizeof(FallEntry));
        if (!ne) return false;
        f->entries = ne;
        f->cap = nc;
    }
    FallEntry *e = &f->entries[f->count++];
    e->x = x; e->y = y; e->z = z;
    e->type = type;
    return true;
}

/* 註冊可墜落固體（已存在則跳過） */
static void RegisterIfSolid(Falling *f, const BlockWorld *world,
                            int x, int y, int z)
{
    u8 id = BlockWorld_Get(world, x, y, z);
    if (!IsFallingSolid(id)) return;
    if (FindEntry(f, x, y, z) >= 0) return;
    AddEntry(f, x, y, z, (BlockID)id);
}

void Falling_Notice(Falling *f, const BlockWorld *world,
                    int x, int y, int z, bool placed)
{
    if (!f || !world) return;

    if (placed) {
        /* 放置：檢查放置格本身，下方為 AIR 即註冊 */
        if (!IsFallingSolid(BlockWorld_Get(world, x, y, z))) return;
        if (BlockWorld_Get(world, x, y - 1, z) != BLOCK_AIR) return;
        RegisterIfSolid(f, world, x, y, z);
        return;
    }

    /* 破壞：掃描被挖格上方直列，註冊所有下方為 AIR 的可墜落固體
     * （起始通常只有緊鄰上方一格；其上的懸空格因下方已是 AIR
     * 也會一併註冊） */
    for (int yy = y + 1; yy < MC_CHUNK_HEIGHT; yy++) {
        if (!IsFallingSolid(BlockWorld_Get(world, x, yy, z))) continue;
        if (BlockWorld_Get(world, x, yy - 1, z) != BLOCK_AIR) continue;
        RegisterIfSolid(f, world, x, yy, z);
    }
}

/* 單輪下落：逐條目檢查，AIR 則搬移、非 AIR 則著地移除 */
static void FallStep(Falling *f, BlockWorld *world,
                     Falling_ChangeFn onChange, void *ctx)
{
    for (int i = 0; i < f->count; i++) {
        FallEntry *e = &f->entries[i];
        int ny = e->y - 1;
        if (ny < 0 ||
            BlockWorld_Get(world, e->x, ny, e->z) != BLOCK_AIR) {
            /* 世界底或著地（固體／流體）：停止，留在原地 */
            f->entries[i] = f->entries[--f->count];
            i--;
            continue;
        }
        /* 搬移：先寫目標格，後清來源格；寫後驗證防越界 */
        BlockWorld_Set(world, e->x, ny, e->z, e->type);
        if (BlockWorld_Get(world, e->x, ny, e->z) != e->type) continue;
        int oy = e->y;
        BlockWorld_Set(world, e->x, oy, e->z, BLOCK_AIR);
        if (onChange) {
            onChange(ctx, e->x, ny, e->z);
            onChange(ctx, e->x, oy, e->z);
        }
        e->y = ny;
        /* 讓出的格（oy）上方若為可墜落固體：續行註冊（連鎖崩塌） */
        if (oy + 1 < MC_CHUNK_HEIGHT) {
            RegisterIfSolid(f, world, e->x, oy + 1, e->z);
        }
    }
}

void Falling_Update(Falling *f, BlockWorld *world, float dt,
                    Falling_ChangeFn onChange, void *ctx)
{
    if (!f || !world) return;

    /* 延遲驗證：移除格內已非對應方塊的條目（玩家破壞墜落中方塊） */
    int i = 0;
    while (i < f->count) {
        FallEntry *e = &f->entries[i];
        if (BlockWorld_Get(world, e->x, e->y, e->z) != e->type) {
            f->entries[i] = f->entries[--f->count];
        } else {
            i++;
        }
    }

    /* while 補償長幀間距的多輪下落 */
    f->timer += dt;
    while (f->timer >= FALLING_STEP_INTERVAL) {
        f->timer -= FALLING_STEP_INTERVAL;
        FallStep(f, world, onChange, ctx);
    }
}