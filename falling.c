/*
 * falling.c - 固體方塊墜落實作（fix/falling-physics）
 *
 * 實作要點：
 *   - 註冊表：動態陣列 {x,y,z,type}，上限 FALLING_MAX_ENTRIES
 *   - 群組偵測：BFS 6-面連通可墜落固體；任一成員有錨定點即整組穩定
 *   - 錨定點：y<=0、下方非 AIR 且非可墜落固體、或六向相鄰格有基岩
 *   - 事件觸發：Falling_Notice 只在玩家破壞／放置後呼叫
 *   - FallStep 每趟依 y 由小而大排序，確保直列由下往上搬移
 *   - 著地：下方變為非 AIR 即移除；世界底（y<0）視為著地
 */
#include "falling.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    int x, y, z;
    BlockID type;
} FallEntry;

struct Falling {
    FallEntry *entries;
    int        count;
    int        cap;
    float      timer;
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

/* 可墜落固體：solid 且非 indestructible；樹葉不墜落（留滯原地） */
static bool IsFallingSolid(u8 id)
{
    if (id == BLOCK_LEAVES) return false;
    const BlockDef *def = Blocks_GetDef((BlockID)id);
    return def->solid && !def->indestructible;
}

/* 錨定點檢查：y<=0、下方非 AIR 且非可墜落固體、或六向有基岩 */
static bool IsAnchored(const BlockWorld *world, int x, int y, int z)
{
    if (y <= 0) return true;

    /* 下方非 AIR 且非可墜落固體（基岩、流體等） */
    u8 below = BlockWorld_Get(world, x, y - 1, z);
    if (below != BLOCK_AIR && !IsFallingSolid(below)) return true;

    /* 六向相鄰格有基岩 */
    static const int dx[6] = {1, -1, 0, 0, 0, 0};
    static const int dy[6] = {0, 0, 1, -1, 0, 0};
    static const int dz[6] = {0, 0, 0, 0, 1, -1};
    for (int i = 0; i < 6; i++) {
        if (BlockWorld_Get(world, x + dx[i], y + dy[i], z + dz[i]) == BLOCK_BEDROCK)
            return true;
    }
    return false;
}

/* 座標是否已有條目；回傳索引或 -1 */
static int FindEntry(const Falling *f, int x, int y, int z)
{
    for (int i = 0; i < f->count; i++) {
        const FallEntry *e = &f->entries[i];
        if (e->x == x && e->y == y && e->z == z) return i;
    }
    return -1;
}

/* 新增條目；滿表或配置失敗回 false */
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

/* BFS 群組檢查：從 (sx,sy,sz) 出發，6-面連通可墜落固體。
 * 回傳 true = 群組有錨定點（穩定）；false = 完全懸空。
 * 若超 FALLING_GROUP_MAX 回 true（保守穩定）。
 * outMembers/outCount 用於回傳群組成員（可為 NULL）。 */
static bool GroupCheck(const BlockWorld *world,
                       int sx, int sy, int sz,
                       FallEntry *outMembers, int *outCount)
{
    typedef struct { int x, y, z; } Coord;
    /* 靜態緩衝區：避免 96KB 堆疊配置（單線呼叫，無遞迴） */
    static Coord queue[FALLING_GROUP_MAX];
    static Coord visited[FALLING_GROUP_MAX];
    int qh = 0, qt = 0, vc = 0;

    queue[qt++] = (Coord){sx, sy, sz};
    visited[vc++] = (Coord){sx, sy, sz};

    static const int dx[6] = {1, -1, 0, 0, 0, 0};
    static const int dy[6] = {0, 0, 1, -1, 0, 0};
    static const int dz[6] = {0, 0, 0, 0, 1, -1};

    while (qh < qt) {
        Coord c = queue[qh++];

        if (IsAnchored(world, c.x, c.y, c.z)) {
            if (outCount) *outCount = 0;
            return true;
        }

        for (int i = 0; i < 6; i++) {
            int nx = c.x + dx[i], ny = c.y + dy[i], nz = c.z + dz[i];
            if (!IsFallingSolid(BlockWorld_Get(world, nx, ny, nz))) continue;

            bool found = false;
            for (int j = 0; j < vc; j++) {
                if (visited[j].x == nx && visited[j].y == ny && visited[j].z == nz) {
                    found = true; break;
                }
            }
            if (found) continue;

            if (vc >= FALLING_GROUP_MAX) {
                if (outCount) *outCount = 0;
                return true;
            }
            visited[vc++] = (Coord){nx, ny, nz};
            queue[qt++] = (Coord){nx, ny, nz};
        }
    }

    /* 無錨定點：輸出所有成員 */
    if (outMembers) {
        for (int i = 0; i < vc; i++) {
            outMembers[i].x = visited[i].x;
            outMembers[i].y = visited[i].y;
            outMembers[i].z = visited[i].z;
            outMembers[i].type = (BlockID)BlockWorld_Get(world, visited[i].x, visited[i].y, visited[i].z);
        }
    }
    if (outCount) *outCount = vc;
    return false;
}

/* 對 (x,y,z) 執行群組檢查；若無錨定點，註冊整個群組 */
static void RegisterGroup(Falling *f, const BlockWorld *world,
                          int x, int y, int z)
{
    u8 id = BlockWorld_Get(world, x, y, z);
    if (!IsFallingSolid(id)) return;
    if (FindEntry(f, x, y, z) >= 0) return;

    static FallEntry members[FALLING_GROUP_MAX];
    int count = 0;
    bool anchored = GroupCheck(world, x, y, z, members, &count);
    if (anchored) return;

    for (int i = 0; i < count; i++) {
        if (FindEntry(f, members[i].x, members[i].y, members[i].z) < 0) {
            if (!AddEntry(f, members[i].x, members[i].y, members[i].z,
                          members[i].type)) {
                /* 註冊表滿／配置失敗：跳過註冊（方塊暫不墜落，不崩潰） */
                TraceLog(LOG_WARNING,
                         "Falling：註冊表已滿，群組 (%d,%d,%d) 未註冊",
                         x, y, z);
                break;
            }
        }
    }
}

void Falling_Notice(Falling *f, const BlockWorld *world,
                    int x, int y, int z, bool placed)
{
    if (!f || !world) return;

    static const int dx[6] = {1, -1, 0, 0, 0, 0};
    static const int dy[6] = {0, 0, 1, -1, 0, 0};
    static const int dz[6] = {0, 0, 0, 0, 1, -1};

    if (placed) {
        /* 放置事件：檢查放置格所屬群組 */
        RegisterGroup(f, world, x, y, z);
    } else {
        /* 破壞事件：檢查被挖格 6 個相鄰格，各自群組檢查 */
        for (int i = 0; i < 6; i++) {
            int nx = x + dx[i], ny = y + dy[i], nz = z + dz[i];
            RegisterGroup(f, world, nx, ny, nz);
        }
    }
}

/* 依 y 由小而大排序（插入排序，穩定且對近似有序的小陣列很快） */
static void SortByY(Falling *f)
{
    for (int i = 1; i < f->count; i++) {
        FallEntry key = f->entries[i];
        int j = i - 1;
        while (j >= 0 && f->entries[j].y > key.y) {
            f->entries[j + 1] = f->entries[j];
            j--;
        }
        f->entries[j + 1] = key;
    }
}

void Falling_Update(Falling *f, BlockWorld *world, float dt,
                    Falling_ChangeFn onChange, void *ctx)
{
    if (!f || !world) return;

    f->timer += dt;
    if (f->timer < FALLING_STEP_INTERVAL) return;
    f->timer -= FALLING_STEP_INTERVAL;
    if (f->timer > FALLING_STEP_INTERVAL) f->timer = 0.0f; /* 防堆積 */

    if (f->count == 0) return;

    /* 由下往上搬移：同一直列下方先動，上方隨後跟進不破形 */
    SortByY(f);

    for (int i = 0; i < f->count; ) {
        FallEntry *e = &f->entries[i];

        /* 延遲清除：該格已不再是同類型（被玩家挖掉／覆蓋）→ 移除條目 */
        if (BlockWorld_Get(world, e->x, e->y, e->z) != e->type) {
            f->entries[i] = f->entries[--f->count];
            continue;  /* 不 advance i，重新處理補上的條目 */
        }

        int below = e->y - 1;

        /* 著地：世界底（y<0）或下方為非 AIR（固體／流體）→ 移除條目，方塊留著 */
        if (below < 0 || BlockWorld_Get(world, e->x, below, e->z) != BLOCK_AIR) {
            f->entries[i] = f->entries[--f->count];
            continue;
        }

        /* 下落一格：原格設 AIR，下方設原類型，通知呼叫端 */
        BlockWorld_Set(world, e->x, below, e->z, e->type);
        BlockWorld_Set(world, e->x, e->y, e->z, BLOCK_AIR);
        e->y = below;
        if (onChange) {
            onChange(ctx, e->x, below, e->z);
            onChange(ctx, e->x, below + 1, e->z);
        }
        i++;
    }
}