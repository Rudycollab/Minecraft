/*
 * save.c - 存檔／讀檔實作（feat/save-load）
 *
 * 實作要點：
 *   - 存檔內容：玩家位置／視角、物品欄、背包計數、動物、
 *     方塊差異（delta）
 *   - 方塊差異偵測：以 worldgen 重生成參考世界，逐格比對，
 *     只記錄與生成結果不同的方塊（玩家破壞／放置）
 *   - 載入：呼叫端先 WorldGen_Generate 重建地形，本函數再套(player)delta
 *   - 二進位格式：magic + version + 玩家 + 物品欄（指派種類）
 *     + 背包計數 + delta 清單 + 動物清單（平台皆小端序，直接
 *     fwrite/fread基本型別）；v1/v2 舊存檔（無數量欄）載入時
 *     自動移轉；v1/v2 無動物資料；v1/v2/v3 無背包（移轉：
 *     快捷列各格數量計入背包）；v4 背包計數移轉見下方
 *     V4_BLOCK_ID_COUNT 註解
 */
#include "save.h"
#include "worldgen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

/* 載入驗證上限：防止損壞／惡意存檔造成資源耗盡 */
#define SAVE_MAX_DELTAS   (1u << 23)   /* 差異筆數上限（800 萬，遠超合法存檔） */
#define SAVE_MAX_COORD    ((MC_WORLD_RADIUS + 2) * MC_CHUNK_SIZE)  /* 座標合法範圍 */
#define SAVE_MAX_PITCH    89.0f        /* 俯仰角上限（度，與 player.c 一致） */
#define SAVE_MAX_TIMER    60.0f        /* 計時器欄位防呆上限（秒） */
#define SAVE_MIGRATE_MAX  64           /* v2/v3 每格數量移轉入背包的上限
                                        *（沿用舊 INV_STACK_MAX） */

/* v4 存檔發布時的背包計數長度：v4 上線時 BlockID 列舉為 0–13
 * （BLOCK_ID_COUNT=14）。其後列舉擴充而未升存檔版號，介於中間
 * 的版次曾以 v4 之名寫出目前長度的陣列，索引 ≥14 為錯位讀到的
 * 垃圾值。載入 v4 時須對每種可能長度逐一驗證（見 V4LayoutFits） */
#define V4_BLOCK_ID_COUNT 14

/* v5 存檔發布時的背包計數長度：v5 上線時 BlockID 列舉為 0–33
 * （BLOCK_ID_COUNT=34）。v6 起新增岩漿反應產物（圓石／黑曜石），
 * 載入 v5 時讀 34 筆、索引 34 以上歸零 */
#define V5_BLOCK_ID_COUNT 34

/* ============================================================
 * 存檔
 * ============================================================ */

/* 寫入基本型別並檢查是否成功 */
static bool WritePrimitive(const void *data, size_t sz, FILE *f)
{
    return fwrite(data, 1, sz, f) == sz;
}

bool Save_Game(const char *path,
               const BlockWorld *world,
               const Player *player,
               const Inventory *inv,
               const Backpack *bp,
               const MobSystem *mobs)
{
    if (!path || !world || !player || !inv || !bp) return false;

    int chunkCount = BlockWorld_ChunkCount(world);
    if (chunkCount <= 0) return false;

    /* 找出已載入 chunk 的邊界 */
    int minCX = INT_MAX, maxCX = INT_MIN;
    int minCZ = INT_MAX, maxCZ = INT_MIN;
    for (int i = 0; i < chunkCount; i++) {
        int cx, cz;
        BlockWorld_ChunkCoord(world, i, &cx, &cz);
        if (cx < minCX) minCX = cx;
        if (cx > maxCX) maxCX = cx;
        if (cz < minCZ) minCZ = cz;
        if (cz > maxCZ) maxCZ = cz;
    }

    /* 重生成參考世界（地形與玩家無干預時完全一致） */
    BlockWorld *ref = BlockWorld_Create();
    if (!ref) return false;
    WorldGen_Generate(ref, minCX, maxCX, minCZ, maxCZ);

    /* 逐格比對，收集差異 */
    /* 先計算差異數量（走訪一次），再寫入 */
    int startX = minCX * MC_CHUNK_SIZE;
    int endX   = (maxCX + 1) * MC_CHUNK_SIZE - 1;
    int startZ = minCZ * MC_CHUNK_SIZE;
    int endZ   = (maxCZ + 1) * MC_CHUNK_SIZE - 1;

    /* 動態陣列收集 delta */
    typedef struct { int x, y, z; u8 id; } Delta;
    Delta *deltas = NULL;
    int deltaCount = 0, deltaCap = 0;

    for (int x = startX; x <= endX; x++) {
        for (int z = startZ; z <= endZ; z++) {
            for (int y = 0; y < MC_CHUNK_HEIGHT; y++) {
                u8 live = BlockWorld_Get(world, x, y, z);
                u8 base = BlockWorld_Get(ref, x, y, z);
                if (live != base) {
                    if (deltaCount == deltaCap) {
                        int nc = deltaCap == 0 ? 256 : deltaCap * 2;
                        Delta *nd = realloc(deltas, (size_t)nc * sizeof(Delta));
                        if (!nd) { free(deltas); BlockWorld_Destroy(ref); return false; }
                        deltas = nd;
                        deltaCap = nc;
                    }
                    deltas[deltaCount++] = (Delta){ x, y, z, live };
                }
            }
        }
    }

    BlockWorld_Destroy(ref);

    /* 寫入檔案：先寫暫檔，成功後原子換入目標路徑。
     * 寫入中途失敗（Disk 滿／損壞）時舊存檔保持完整，不會被截斷。 */
    char tmpPath[512];
    int n = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmpPath)) {
        free(deltas);
        return false;
    }
    FILE *f = fopen(tmpPath, "wb");
    if (!f) { free(deltas); return false; }

    bool ok = true;
    u32 magic = SAVE_MAGIC;
    u32 ver   = SAVE_VERSION;
    ok = ok && WritePrimitive(&magic, sizeof(magic), f);
    ok = ok && WritePrimitive(&ver, sizeof(ver), f);

    /* 玩家：位置（腳底）＋視角 */
    float px = player->body.pos.x;
    float py = player->body.pos.y;
    float pz = player->body.pos.z;
    float yaw = player->yaw;
    float pitch = player->pitch;
    ok = ok && WritePrimitive(&px, sizeof(px), f);
    ok = ok && WritePrimitive(&py, sizeof(py), f);
    ok = ok && WritePrimitive(&pz, sizeof(pz), f);
    ok = ok && WritePrimitive(&yaw, sizeof(yaw), f);
    ok = ok && WritePrimitive(&pitch, sizeof(pitch), f);

    /* 物品欄：9 格指派種類＋選取格（v2 起有數量、v4 起數量移入背包） */
    u8 slots[INV_SLOT_COUNT];
    for (int i = 0; i < INV_SLOT_COUNT; i++)
        slots[i] = (u8)inv->slots[i];
    ok = ok && WritePrimitive(slots, sizeof(slots), f);
    i32 selected = inv->selected;
    ok = ok && WritePrimitive(&selected, sizeof(selected), f);

    /* 背包計數（v4）：以 BlockID 索引的固定陣列 */
    i32 bpCounts[BLOCK_ID_COUNT];
    for (int i = 0; i < BLOCK_ID_COUNT; i++)
        bpCounts[i] = bp->counts[i];
    ok = ok && WritePrimitive(bpCounts, sizeof(bpCounts), f);

    /* 方塊差異 */
    u32 dc = (u32)deltaCount;
    ok = ok && WritePrimitive(&dc, sizeof(dc), f);
    for (u32 i = 0; i < dc && ok; i++) {
        ok = ok && WritePrimitive(&deltas[i].x, sizeof(deltas[i].x), f);
        ok = ok && WritePrimitive(&deltas[i].y, sizeof(deltas[i].y), f);
        ok = ok && WritePrimitive(&deltas[i].z, sizeof(deltas[i].z), f);
        ok = ok && WritePrimitive(&deltas[i].id, sizeof(deltas[i].id), f);
    }

    /* 動物（v3）：型別／腳底位置／面朝／生命／行走狀態；
     * heartTimer／hurtTimer 為暫時性效果，不儲存 */
    u32 mc = mobs ? (u32)mobs->count : 0u;
    ok = ok && WritePrimitive(&mc, sizeof(mc), f);
    for (u32 i = 0; i < mc && ok; i++) {
        const Mob *m = &mobs->mobs[i];
        u8    type        = (u8)m->type;
        float x           = m->body.pos.x;
        float y           = m->body.pos.y;
        float z           = m->body.pos.z;
        float yaw         = m->yaw;
        float health      = m->health;
        u8    walking     = m->walking ? 1u : 0u;
        float walkPhase   = m->walkPhase;
        float wanderTimer = m->wanderTimer;
        float soundTimer  = m->soundTimer;
        ok = ok && WritePrimitive(&type,  sizeof(type),  f);
        ok = ok && WritePrimitive(&x,     sizeof(x),     f);
        ok = ok && WritePrimitive(&y,     sizeof(y),     f);
        ok = ok && WritePrimitive(&z,     sizeof(z),     f);
        ok = ok && WritePrimitive(&yaw,   sizeof(yaw),   f);
        ok = ok && WritePrimitive(&health,sizeof(health),f);
        ok = ok && WritePrimitive(&walking,sizeof(walking),f);
        ok = ok && WritePrimitive(&walkPhase,  sizeof(walkPhase),  f);
        ok = ok && WritePrimitive(&wanderTimer,sizeof(wanderTimer),f);
        ok = ok && WritePrimitive(&soundTimer, sizeof(soundTimer), f);
    }

    free(deltas);

    /* 寫入過程有失敗或 fclose 回傳非 0（緩衝區未完整寫出，含 Disk 滿）
     * → 移除暫檔，舊存檔保持完整 */
    if (!ok || fclose(f) != 0) {
        remove(tmpPath);
        return false;
    }
    /* 原子置換：成功時舊存檔被完整新存檔取代。
     * 注意：Windows CRT 的 rename() 「不覆」已存在目標檔（直接回 -1），
     * 與 POSIX 語義不同；故先試 rename，失敗時先刪舊檔再 retry。
     * 仍失敗（跨磁碟／權限）時移除暫檔、回報錯誤 */
    if (rename(tmpPath, path) != 0) {
        if (remove(path) != 0 || rename(tmpPath, path) != 0) {
            remove(tmpPath);
            return false;
        }
    }
    return true;
}

/* ============================================================
 * 讀檔
 * ============================================================ */

/* 讀取基本型別並檢查是否成功 */
static bool ReadPrimitive(void *data, size_t sz, FILE *f)
{
    return fread(data, 1, sz, f) == sz;
}

/* v4 長度判別乾跑：自 countsPos 起將剩餘檔案解讀為
 * 「n 個計數＋delta 區段＋動物區段」，檢查是否恰好讀到 EOF。
 * 僅做結構驗證、不套用任何副作用；delta／動物的數值驗證
 * 仍由正式解析負責。 */
static bool V4LayoutFits(FILE *f, unsigned long long fileSize,
                         long countsPos, int n)
{
    unsigned long long pos = (unsigned long long)countsPos
                            + (unsigned long long)n * 4u;
    u32 dc = 0, mc = 0;
    /* delta 筆數位 */
    if (pos + 4 > fileSize) return false;
    fseek(f, (long)pos, SEEK_SET);
    if (!ReadPrimitive(&dc, sizeof(dc), f)) return false;
    pos += 4;
    /* delta 項目：i32 x3＋u8 id＝13 位元組 */
    pos += (unsigned long long)dc * 13u;
    /* 動物數欄位 */
    if (pos + 4 > fileSize) return false;
    fseek(f, (long)pos, SEEK_SET);
    if (!ReadPrimitive(&mc, sizeof(mc), f)) return false;
    pos += 4;
    /* 動物項目：u8＋float x8＋u8＋float x3＝34 位元組 */
    pos += (unsigned long long)mc * 34u;
    return pos == fileSize;
}

bool Load_Game(const char *path,
               BlockWorld *world,
               Player *player,
               Inventory *inv,
               Backpack *bp,
               MobSystem *mobs,
               bool *mobsLoaded)
{
    if (!path || !world || !player || !inv || !bp) return false;
    if (mobsLoaded) *mobsLoaded = false;

    FILE *f = fopen(path, "rb");
    if (!f) return false;

    /* 檔案大小（v4 計數長度判別的 EOF 驗證用；失敗時 -1） */
    long fileSize = -1;
    fseek(f, 0, SEEK_END);
    fileSize = ftell(f);
    fseek(f, 0, SEEK_SET);

    bool ok = true;
    u32 magic = 0, ver = 0;
    ok = ok && ReadPrimitive(&magic, sizeof(magic), f);
    ok = ok && ReadPrimitive(&ver, sizeof(ver), f);
    if (!ok || magic != SAVE_MAGIC || ver < 1u || ver > SAVE_VERSION) {
        /* v1/v2/v3 舊存檔可移轉（v1/v2 無動物、v1~v3 無背包） */
        fclose(f);
        return false;
    }

    /* 玩家：數值須為有限值（防損壞存檔的 NaN/Inf），俯仰角夾到合法範圍 */
    float px, py, pz, yaw, pitch;
    ok = ok && ReadPrimitive(&px, sizeof(px), f);
    ok = ok && ReadPrimitive(&py, sizeof(py), f);
    ok = ok && ReadPrimitive(&pz, sizeof(pz), f);
    ok = ok && ReadPrimitive(&yaw, sizeof(yaw), f);
    ok = ok && ReadPrimitive(&pitch, sizeof(pitch), f);
    if (ok) {
        if (!isfinite(px) || !isfinite(py) || !isfinite(pz) ||
            !isfinite(yaw) || !isfinite(pitch)) {
            fclose(f);
            return false;
        }
        if (pitch > SAVE_MAX_PITCH)  pitch = SAVE_MAX_PITCH;
        if (pitch < -SAVE_MAX_PITCH) pitch = -SAVE_MAX_PITCH;
        Physics_Init(&player->body, px, py, pz);
        player->yaw   = yaw;
        player->pitch = pitch;
        player->bobPhase = 0.0f;
        player->bobAmp   = 0.0f;
        /* 生命（feat/health）：不存檔；載入時補滿生命與氧氣
         *（speedTimer 同為暫時性欄位，一併重設避免未初始化） */
        player->health     = MC_PLAYER_MAX_HEALTH;
        player->air        = MC_PLAYER_MAX_AIR;
        player->regenTimer = 0.0f;
        player->speedTimer = 0.0f;
        player->hurtTimer  = 0.0f;
        player->hurtSoundCd = 0.0f;
    }

    /* 物品欄＋背包：
     *   v1：僅方塊 ID（非空格數量視為 1）
     *   v2/v3：方塊 ID＋每格數量（移轉時數量計入背包）
     *   v4 以上：僅指派種類，數量在後面的背包區段 */
    u8 slots[INV_SLOT_COUNT];
    i32 selected = 0;
    Backpack_Init(bp);
    ok = ok && ReadPrimitive(slots, sizeof(slots), f);
    if (ver == 2u || ver == 3u) {
        /* v2/v3：每格數量 → 移轉入背包 */
        i32 counts[INV_SLOT_COUNT];
        ok = ok && ReadPrimitive(counts, sizeof(counts), f);
        ok = ok && ReadPrimitive(&selected, sizeof(selected), f);
        if (ok) {
            for (int i = 0; i < INV_SLOT_COUNT; i++) {
                i32 c = counts[i];
                if (c < 0) c = 0;
                if (c > SAVE_MIGRATE_MAX) c = SAVE_MIGRATE_MAX;
                if (c <= 0) {
                    slots[i] = BLOCK_AIR;   /* 空格（舊格式語義） */
                } else if (slots[i] < BLOCK_ID_COUNT) {
                    bp->counts[slots[i]] += c;
                }
            }
        }
    } else {
        ok = ok && ReadPrimitive(&selected, sizeof(selected), f);
        if (ok && ver == 1u) {
            /* v1 移轉：非空格數量視為 1 */
            for (int i = 0; i < INV_SLOT_COUNT; i++)
                if (slots[i] != BLOCK_AIR && slots[i] < BLOCK_ID_COUNT)
                    bp->counts[slots[i]]++;
        }
    }
    if (ok) {
        for (int i = 0; i < INV_SLOT_COUNT; i++)
            inv->slots[i] = (slots[i] < BLOCK_ID_COUNT)
                          ? (BlockID)slots[i] : BLOCK_AIR;
        inv->selected = (selected >= 0 && selected < INV_SLOT_COUNT)
                      ? selected : 0;
    }

    /* 背包計數：
      *   v6：目前 BLOCK_ID_COUNT 長度，直接讀取
      *   v5：發布時 34 筆（V5_BLOCK_ID_COUNT），直接讀取；
      *       索引 34 以上歸零（v6 新增 BlockID）
      *   v4：逐一嘗試候選長度（發布時的 14／34／目前長度），取
      *       「尾部 delta／動物區段恰好讀到 EOF」者；索引 ≥14
      *       一律歸零——v4 時期列舉僅 0–13，任何介於其後的數值
      *       （含中間版次錯位讀到的垃圾值）皆非合法資料 */
    if (ok && (ver == 4u || ver == 5u || ver == 6u)) {
        bool got = false;
        if (ver >= 5u) {
            int nRead = (ver == 5u) ? V5_BLOCK_ID_COUNT : BLOCK_ID_COUNT;
            i32 bpCounts[BLOCK_ID_COUNT];   /* nRead ≤ BLOCK_ID_COUNT */
            ok = ok && ReadPrimitive(bpCounts, sizeof(i32) * (size_t)nRead, f);
            if (ok) {
                for (int i = 0; i < nRead; i++)
                    bp->counts[i] = (bpCounts[i] < 0) ? 0 : bpCounts[i];
                for (int i = nRead; i < BLOCK_ID_COUNT; i++)
                    bp->counts[i] = 0;   /* 該版未寫入的索引（v6 新增）歸零 */
                got = true;
            }
        } else {
            long countsPos = ftell(f);
            int cand[3];
            int ncand = 0;
            cand[ncand++] = V4_BLOCK_ID_COUNT;
            if (V5_BLOCK_ID_COUNT != V4_BLOCK_ID_COUNT)
                cand[ncand++] = V5_BLOCK_ID_COUNT;
            if (BLOCK_ID_COUNT != V4_BLOCK_ID_COUNT &&
                BLOCK_ID_COUNT != V5_BLOCK_ID_COUNT)
                cand[ncand++] = BLOCK_ID_COUNT;
            if (fileSize < 0 || countsPos < 0) {
                ok = false;
            } else {
                for (int ci = 0; ci < ncand && !got; ci++) {
                    int n = cand[ci];
                    if (n > BLOCK_ID_COUNT) continue;   /* 防呆：只讀容得下的長度 */
                    if (!V4LayoutFits(f, (unsigned long long)fileSize,
                                      countsPos, n)) continue;
                    i32 tmp[BLOCK_ID_COUNT];   /* n ≤ BLOCK_ID_COUNT */
                    memset(tmp, 0, sizeof(tmp));
                    fseek(f, countsPos, SEEK_SET);
                    ok = fread(tmp, sizeof(tmp[0]), (size_t)n, f)
                         == (size_t)n;
                    if (ok) {
                        for (int i = 0; i < n; i++)
                            bp->counts[i] = (tmp[i] < 0) ? 0 : tmp[i];
                        got = true;
                    }
                }
            }
            if (ok) {
                /* v4 時期 BlockID 僅 0–13；其後索引一律歸零 */
                for (int i = V4_BLOCK_ID_COUNT; i < BLOCK_ID_COUNT; i++)
                    bp->counts[i] = 0;
                if (!got) ok = false;
            }
        }
        bp->counts[BLOCK_AIR] = 0;
    }

    /* 方塊差異：筆數上限＋座標／高度／ID 驗證，
     * 防止損壞存檔觸發無限迴圈或範圍外的 BlockWorld_Set */
    u32 dc = 0;
    ok = ok && ReadPrimitive(&dc, sizeof(dc), f);
    if (ok && dc > SAVE_MAX_DELTAS) ok = false;
    for (u32 i = 0; i < dc && ok; i++) {
        i32 x, y, z;
        u8 id;
        ok = ok && ReadPrimitive(&x, sizeof(x), f);
        ok = ok && ReadPrimitive(&y, sizeof(y), f);
        ok = ok && ReadPrimitive(&z, sizeof(z), f);
        ok = ok && ReadPrimitive(&id, sizeof(id), f);
        if (!ok) break;
        if (id >= BLOCK_ID_COUNT ||
            x < -SAVE_MAX_COORD || x > SAVE_MAX_COORD ||
            z < -SAVE_MAX_COORD || z > SAVE_MAX_COORD ||
            y < 0 || y >= MC_CHUNK_HEIGHT) {
            ok = false;   /* 損壞的差異資料：整個載入失敗 */
            break;
        }
        BlockWorld_Set(world, x, y, z, (BlockID)id);
    }

    /* 動物（v3）：v1/v2 舊存檔無此區段（mobsLoaded 保持 false，
     * 呼叫端須自行 Mobs_Init）；mobs 為 NULL 時跳過 */
    if (ok && ver >= 3u) {
        u32 mc = 0;
        ok = ok && ReadPrimitive(&mc, sizeof(mc), f);
        if (ok && mobs) {
            mobs->count = 0;
            for (u32 i = 0; i < mc && ok; i++) {
                u8    type, walking;
                float x, y, z, yaw, health, walkPhase, wanderTimer, soundTimer;
                ok = ok && ReadPrimitive(&type,  sizeof(type),  f);
                ok = ok && ReadPrimitive(&x,     sizeof(x),     f);
                ok = ok && ReadPrimitive(&y,     sizeof(y),     f);
                ok = ok && ReadPrimitive(&z,     sizeof(z),     f);
                ok = ok && ReadPrimitive(&yaw,   sizeof(yaw),   f);
                ok = ok && ReadPrimitive(&health,sizeof(health),f);
                ok = ok && ReadPrimitive(&walking,sizeof(walking),f);
                ok = ok && ReadPrimitive(&walkPhase,  sizeof(walkPhase),  f);
                ok = ok && ReadPrimitive(&wanderTimer,sizeof(wanderTimer),f);
                ok = ok && ReadPrimitive(&soundTimer, sizeof(soundTimer), f);
                if (ok) {
                    /* 數值驗證：非有限值或超範圍的欄位視為存檔損壞 */
                    if (!isfinite(x) || !isfinite(y) || !isfinite(z) ||
                        !isfinite(yaw) || !isfinite(health) ||
                        !isfinite(walkPhase) || !isfinite(wanderTimer) ||
                        !isfinite(soundTimer) ||
                        x < -SAVE_MAX_COORD || x > SAVE_MAX_COORD ||
                        z < -SAVE_MAX_COORD || z > SAVE_MAX_COORD ||
                        y < -1000.0f || y > 10000.0f) {
                        ok = false;
                        break;
                    }
                    /* 防呆夾限：生命與計時器收斂到合理範圍 */
                    if (health < 0.0f) health = 0.0f;
                    if (health > 100.0f) health = 100.0f;
                    if (walkPhase   < 0.0f) walkPhase   = 0.0f;
                    if (wanderTimer < 0.0f || wanderTimer > SAVE_MAX_TIMER)
                        wanderTimer = 0.0f;
                    if (soundTimer  < 0.0f || soundTimer  > SAVE_MAX_TIMER)
                        soundTimer  = 0.0f;
                }
                if (ok && type < (u8)MOB_TYPE_COUNT && mobs->count < MOBS_MAX) {
                    Mob *m = &mobs->mobs[mobs->count++];
                    m->type = (MobType)type;
                    Physics_Init(&m->body, x, y, z);
                    Mobs_ApplyTraits(m);   /* 依型別還原physical尺寸 */
                    m->yaw         = yaw;
                    m->health      = health;
                    m->walking     = walking != 0u;
                    m->walkPhase   = walkPhase;
                    m->wanderTimer = wanderTimer;
                    m->soundTimer  = soundTimer;
                    m->heartTimer  = 0.0f;
                    m->hurtTimer   = 0.0f;
                }
            }
            if (ok) *mobsLoaded = true;
        }
    }

    fclose(f);
    return ok;
}