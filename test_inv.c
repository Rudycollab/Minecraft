/*
 * test_inv.c - 物品欄（收集制）＋存檔回合單元測試
 *
 * 驗證：
 *   1. 初始狀態為空（不再預填全部方塊）
 *   2. 收集：同類堆疊、異類放下一格、無效 ID 忽略
 *   3. 堆疊上限 INV_STACK_MAX
 *   4. 放置消耗：數量遞減、歸零時格子清空
 *   5. 存檔回合（v3）：數量、選取格與動物資料完整還原
 *   6. v1 舊存檔移轉：非空格數量視為 1、無動物資料
 *   7. 吃肉加速：牛肉／豬肉可吃並計時，非肉類與空格不吃
 *   8. 動物補充生成：低於門檻定時補充、高於門檻不生成
 */
#include "blocks.h"
#include "save.h"
#include "worldgen.h"
#include "player.h"
#include "mobs.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("  FAIL: %s\n", msg); } \
} while (0)

/* 測試 1：初始狀態為空 */
static void TestInitEmpty(void)
{
    printf("TestInitEmpty...\n");
    Inventory inv;
    Inv_Init(&inv);
    bool empty = true;
    for (int i = 0; i < INV_SLOT_COUNT; i++)
        if (inv.slots[i] != BLOCK_AIR || inv.counts[i] != 0)
            empty = false;
    CHECK(empty, "inventory should start empty");
    CHECK(Inv_SelectedBlock(&inv) == BLOCK_AIR, "selected should be AIR");
    CHECK(Inv_SelectedCount(&inv) == 0, "selected count should be 0");
}

/* 測試 2：收集與堆疊 */
static void TestAddStack(void)
{
    printf("TestAddStack...\n");
    Inventory inv;
    Inv_Init(&inv);

    Inv_AddBlock(&inv, BLOCK_STONE);
    CHECK(inv.slots[0] == BLOCK_STONE && inv.counts[0] == 1,
          "first add goes to slot 0");

    Inv_AddBlock(&inv, BLOCK_STONE);
    CHECK(inv.counts[0] == 2, "same type stacks");
    CHECK(inv.slots[1] == BLOCK_AIR, "same type does not open new slot");

    Inv_AddBlock(&inv, BLOCK_GRASS);
    CHECK(inv.slots[1] == BLOCK_GRASS && inv.counts[1] == 1,
          "different type goes to next slot");

    /* 無效 ID 忽略 */
    Inv_AddBlock(&inv, BLOCK_AIR);
    Inv_AddBlock(&inv, (BlockID)99);
    Inv_AddBlock(&inv, (BlockID)-1);
    bool unchanged = true;
    for (int i = 0; i < INV_SLOT_COUNT; i++)
        if (inv.counts[i] > 2) unchanged = false;
    CHECK(unchanged, "invalid ids ignored");
}

/* 測試 3：堆疊上限 */
static void TestStackCap(void)
{
    printf("TestStackCap...\n");
    Inventory inv;
    Inv_Init(&inv);
    for (int i = 0; i < INV_STACK_MAX + 10; i++)
        Inv_AddBlock(&inv, BLOCK_DIRT);
    CHECK(inv.counts[0] == INV_STACK_MAX, "count capped at INV_STACK_MAX");
}

/* 測試 4：放置消耗 */
static void TestConsume(void)
{
    printf("TestConsume...\n");
    Inventory inv;
    Inv_Init(&inv);
    Inv_AddBlock(&inv, BLOCK_SAND);
    Inv_AddBlock(&inv, BLOCK_SAND);
    Inv_AddBlock(&inv, BLOCK_SAND);
    inv.selected = 0;

    Inv_ConsumeSelected(&inv);
    CHECK(inv.counts[0] == 2 && inv.slots[0] == BLOCK_SAND,
          "consume decrements count");

    Inv_ConsumeSelected(&inv);
    Inv_ConsumeSelected(&inv);
    CHECK(inv.counts[0] == 0 && inv.slots[0] == BLOCK_AIR,
          "slot empties when count reaches zero");

    /* 空格再消耗：無操作、不越界 */
    Inv_ConsumeSelected(&inv);
    CHECK(inv.counts[0] == 0 && inv.slots[0] == BLOCK_AIR,
          "consume on empty slot is no-op");
}

/* 測試 5：存檔回合（v3：物品欄＋動物） */
static void TestSaveLoad(void)
{
    printf("TestSaveLoad...\n");
    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, 0, 0, 0, 0);

    Player p;
    Player_Init(&p, 8.0f, 24.0f, 8.0f, 0.0f, -25.0f);

    Inventory inv;
    Inv_Init(&inv);
    Inv_AddBlock(&inv, BLOCK_STONE);
    Inv_AddBlock(&inv, BLOCK_STONE);
    Inv_AddBlock(&inv, BLOCK_SAND);
    inv.selected = 1;

    /* 動物系統：兩隻（牛帶傷、雞滿血行走中） */
    MobSystem mobs;
    mobs.count = 2;
    mobs.mobs[0].type = MOB_COW;
    Physics_Init(&mobs.mobs[0].body, 5.5f, 20.0f, 6.5f);
    Mobs_ApplyTraits(&mobs.mobs[0]);
    mobs.mobs[0].yaw = 123.0f;
    mobs.mobs[0].health = 7.5f;
    mobs.mobs[0].walking = false;
    mobs.mobs[0].walkPhase = 0.0f;
    mobs.mobs[0].wanderTimer = 2.5f;
    mobs.mobs[0].soundTimer = 6.0f;
    mobs.mobs[1].type = MOB_CHICKEN;
    Physics_Init(&mobs.mobs[1].body, 9.25f, 21.0f, 7.75f);
    Mobs_ApplyTraits(&mobs.mobs[1]);
    mobs.mobs[1].yaw = 300.0f;
    mobs.mobs[1].health = 4.0f;
    mobs.mobs[1].walking = true;
    mobs.mobs[1].walkPhase = 1.25f;
    mobs.mobs[1].wanderTimer = 0.5f;
    mobs.mobs[1].soundTimer = 3.0f;

    /* 高空中放石頭（必為差異）＋找一個實心方塊破壞成空氣（必為差異） */
    BlockWorld_Set(w, 2, 200, 2, BLOCK_STONE);
    int bx = -1, by = -1, bz = -1;
    for (int y = 0; y < MC_CHUNK_HEIGHT && bx < 0; y++)
        for (int x = 0; x < MC_CHUNK_SIZE && bx < 0; x++)
            for (int z = 0; z < MC_CHUNK_SIZE && bx < 0; z++)
                if (BlockWorld_Get(w, x, y, z) != BLOCK_AIR) {
                    bx = x; by = y; bz = z;
                }
    CHECK(bx >= 0, "terrain has at least one solid block");
    if (bx >= 0) BlockWorld_Set(w, bx, by, bz, BLOCK_AIR);

    bool ok = Save_Game("test_inv.sav", w, &p, &inv, &mobs);
    CHECK(ok, "save succeeds");

    /* 載入至新世界＋新物品欄＋新動物系統 */
    BlockWorld *w2 = BlockWorld_Create();
    WorldGen_Generate(w2, 0, 0, 0, 0);
    Player p2;
    Inventory inv2;
    Inv_Init(&inv2);
    MobSystem mobs2;
    mobs2.count = 0;
    bool mobsLoaded = false;
    ok = Load_Game("test_inv.sav", w2, &p2, &inv2, &mobs2, &mobsLoaded);
    CHECK(ok, "load succeeds");
    CHECK(mobsLoaded, "v3 save reports mobs loaded");

    CHECK(inv2.slots[0] == BLOCK_STONE && inv2.counts[0] == 2,
          "v2 slot 0 (stone x2) round-trips");
    CHECK(inv2.slots[1] == BLOCK_SAND && inv2.counts[1] == 1,
          "v2 slot 1 (sand x1) round-trips");
    CHECK(inv2.selected == 1, "selected slot round-trips");
    CHECK(BlockWorld_Get(w2, 2, 200, 2) == BLOCK_STONE,
          "placed-block delta applied");
    if (bx >= 0)
        CHECK(BlockWorld_Get(w2, bx, by, bz) == BLOCK_AIR,
              "broken-block delta applied");

    /* 動物回合：數量、型別、位置、面朝、生命、行走狀態 */
    CHECK(mobs2.count == 2, "mob count round-trips");
    if (mobs2.count == 2) {
        CHECK(mobs2.mobs[0].type == MOB_COW, "mob 0 type round-trips");
        CHECK(mobs2.mobs[0].body.pos.x == 5.5f &&
              mobs2.mobs[0].body.pos.y == 20.0f &&
              mobs2.mobs[0].body.pos.z == 6.5f,
              "mob 0 position round-trips");
        CHECK(mobs2.mobs[0].yaw == 123.0f, "mob 0 yaw round-trips");
        CHECK(mobs2.mobs[0].health == 7.5f, "mob 0 health round-trips");
        CHECK(!mobs2.mobs[0].walking, "mob 0 walking flag round-trips");
        CHECK(mobs2.mobs[0].wanderTimer == 2.5f &&
              mobs2.mobs[0].soundTimer == 6.0f,
              "mob 0 timers round-trip");
        CHECK(mobs2.mobs[1].type == MOB_CHICKEN, "mob 1 type round-trips");
        CHECK(mobs2.mobs[1].walking && mobs2.mobs[1].walkPhase == 1.25f,
              "mob 1 walking state round-trips");
        CHECK(mobs2.mobs[0].body.halfWidth > 0.0f &&
              mobs2.mobs[0].body.height > 0.0f,
              "mob traits (halfWidth/height) restored");
    }

    BlockWorld_Destroy(w);
    BlockWorld_Destroy(w2);
    remove("test_inv.sav");
}

/* 測試 6：v1 舊存檔移轉 */
static void TestV1Migration(void)
{
    printf("TestV1Migration...\n");
    /* 手動寫 v1 格式：magic, ver=1, 玩家(5 floats), slots(9 u8),
     * selected(i32), deltaCount(u32)=0 */
    FILE *f = fopen("test_inv_v1.sav", "wb");
    CHECK(f != NULL, "open v1 test file");
    if (f) {
        u32 magic = SAVE_MAGIC;
        u32 ver = 1u;
        float px = 8.0f, py = 24.0f, pz = 8.0f;
        float yaw = 0.0f, pitch = -25.0f;
        u8 slots[INV_SLOT_COUNT] = {
            BLOCK_STONE, BLOCK_DIRT, 0, 0, 0, 0, 0, 0, 0
        };
        i32 selected = 0;
        u32 dc = 0;
        fwrite(&magic, sizeof(magic), 1, f);
        fwrite(&ver, sizeof(ver), 1, f);
        fwrite(&px, sizeof(px), 1, f);
        fwrite(&py, sizeof(py), 1, f);
        fwrite(&pz, sizeof(pz), 1, f);
        fwrite(&yaw, sizeof(yaw), 1, f);
        fwrite(&pitch, sizeof(pitch), 1, f);
        fwrite(slots, sizeof(slots), 1, f);
        fwrite(&selected, sizeof(selected), 1, f);
        fwrite(&dc, sizeof(dc), 1, f);
        fclose(f);
    }

    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, 0, 0, 0, 0);
    Player p;
    Inventory inv;
    Inv_Init(&inv);
    MobSystem mobs;
    mobs.count = 0;
    bool mobsLoaded = true;
    bool ok = Load_Game("test_inv_v1.sav", w, &p, &inv, &mobs, &mobsLoaded);
    CHECK(ok, "v1 save loads");
    CHECK(!mobsLoaded, "v1 save has no mob data");
    CHECK(mobs.count == 0, "v1 load leaves mob system untouched");
    CHECK(inv.slots[0] == BLOCK_STONE && inv.counts[0] == 1,
          "v1 stone migrated with count 1");
    CHECK(inv.slots[1] == BLOCK_DIRT && inv.counts[1] == 1,
          "v1 dirt migrated with count 1");
    CHECK(inv.slots[2] == BLOCK_AIR && inv.counts[2] == 0,
          "v1 empty slot stays empty");

    BlockWorld_Destroy(w);
    remove("test_inv_v1.sav");
}

/* 測試 7：placeable 屬性（羊毛可放置；肉／羽毛／水僅為物品） */
static void TestPlaceableFlags(void)
{
    printf("TestPlaceableFlags...\n");
    CHECK(Blocks_GetDef(BLOCK_WOOL)->placeable, "wool is placeable");
    CHECK(!Blocks_GetDef(BLOCK_BEEF)->placeable, "beef is not placeable");
    CHECK(!Blocks_GetDef(BLOCK_PORK)->placeable, "pork is not placeable");
    CHECK(!Blocks_GetDef(BLOCK_FEATHER)->placeable, "feather is not placeable");
    CHECK(Blocks_GetDef(BLOCK_WATER)->placeable, "water is placeable");
    CHECK(Blocks_GetDef(BLOCK_STONE)->placeable, "stone is placeable");
    CHECK(Blocks_GetDef(BLOCK_DIRT)->placeable, "dirt is placeable");
    CHECK(Blocks_GetDef(BLOCK_WOOD)->placeable, "wood is placeable");
    CHECK(Blocks_GetDef(BLOCK_LEAVES)->placeable, "leaves is placeable");
}

/* 測試 8：動物戰鬥（扣血、致死移除、掉落物入物品欄） */
static void TestMobCombat(void)
{
    printf("TestMobCombat...\n");
    Inventory inv;
    Inv_Init(&inv);

    MobSystem mobs;
    mobs.count = 2;
    /* 牛：10 HP、掉落 BEEF x2 */
    mobs.mobs[0].type = MOB_COW;
    Physics_Init(&mobs.mobs[0].body, 1.0f, 20.0f, 1.0f);
    Mobs_ApplyTraits(&mobs.mobs[0]);
    mobs.mobs[0].health = 10.0f;
    /* 雞：4 HP、掉落 FEATHER x1 */
    mobs.mobs[1].type = MOB_CHICKEN;
    Physics_Init(&mobs.mobs[1].body, 3.0f, 20.0f, 3.0f);
    Mobs_ApplyTraits(&mobs.mobs[1]);
    mobs.mobs[1].health = 4.0f;

    /* 生命比例：初始滿血 */
    CHECK(Mobs_HealthFrac(&mobs, 0) == 1.0f, "cow starts full health");
    CHECK(Mobs_HealthFrac(&mobs, 1) == 1.0f, "chicken starts full health");

    /* 非致死傷害：牛扣 4 → 6/10，仍存活 */
    Mobs_Damage(&mobs, 0, 4.0f, &inv);
    CHECK(mobs.count == 2, "mob survives non-lethal damage");
    CHECK(mobs.mobs[0].health == 6.0f, "damage reduces health");
    CHECK(Mobs_HealthFrac(&mobs, 0) == 0.6f, "health fraction reflects damage");

    /* 箭矢致死：雞 4 HP 受 4 傷 → 死亡移除、掉落羽毛 */
    Mobs_HitByArrow(&mobs, 1, 4.0f, &inv);
    CHECK(mobs.count == 1, "lethal arrow removes mob");
    CHECK(mobs.mobs[0].type == MOB_COW, "survivor is the cow (swap with last)");
    bool gotFeather = false;
    for (int i = 0; i < INV_SLOT_COUNT; i++)
        if (inv.slots[i] == BLOCK_FEATHER && inv.counts[i] == 1)
            gotFeather = true;
    CHECK(gotFeather, "chicken drops 1 feather");

    /* 直接終結：牛死亡、掉落 BEEF x2 */
    Mobs_Kill(&mobs, 0, &inv);
    CHECK(mobs.count == 0, "kill removes last mob");
    bool gotBeef = false;
    for (int i = 0; i < INV_SLOT_COUNT; i++)
        if (inv.slots[i] == BLOCK_BEEF && inv.counts[i] == 2)
            gotBeef = true;
    CHECK(gotBeef, "cow drops 2 beef");

    /* 無效索引：no-op、不越界 */
    Mobs_Damage(&mobs, 0, 5.0f, &inv);
    Mobs_Kill(&mobs, -1, &inv);
    Mobs_HitByArrow(&mobs, 99, 5.0f, &inv);
    CHECK(mobs.count == 0, "invalid index is no-op");
    CHECK(Mobs_HealthFrac(&mobs, 0) == 0.0f, "health frac of missing mob is 0");
}

/* 測試 9：吃肉提升跑速（Player_EatMeat） */
static void TestEatMeat(void)
{
    printf("TestEatMeat...\n");
    Inventory inv;
    Player pl;
    Inv_Init(&inv);
    Player_Init(&pl, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    CHECK(pl.speedTimer == 0.0f, "speedTimer starts at zero");

    /* 空格：無法吃 */
    CHECK(!Player_EatMeat(&pl, &inv), "empty slot: eat fails");
    CHECK(pl.speedTimer == 0.0f, "failed eat grants no boost");

    /* 牛肉：消耗一個並獲得加成 */
    Inv_AddBlock(&inv, BLOCK_BEEF);
    inv.selected = 0;
    CHECK(Inv_SelectedBlock(&inv) == BLOCK_BEEF, "slot 0 is beef");
    CHECK(Player_EatMeat(&pl, &inv), "eat beef succeeds");
    CHECK(Inv_SelectedCount(&inv) == 0, "beef consumed to zero");
    CHECK(pl.speedTimer == MC_EAT_BOOST_TIME, "boost timer set");

    /* 第二塊牛肉：重新計時（不疊加） */
    pl.speedTimer = 1.0f;
    Inv_AddBlock(&inv, BLOCK_BEEF);
    inv.selected = 0;
    CHECK(Player_EatMeat(&pl, &inv), "eat second beef succeeds");
    CHECK(pl.speedTimer == MC_EAT_BOOST_TIME, "timer refreshed, not stacked");

    /* 豬肉：同樣可吃（消耗後第 0 格清空，肉類放回第 0 格） */
    Inv_AddBlock(&inv, BLOCK_PORK);
    inv.selected = 0;
    CHECK(Inv_SelectedBlock(&inv) == BLOCK_PORK, "slot 0 is pork");
    CHECK(Player_EatMeat(&pl, &inv), "eat pork succeeds");
    CHECK(Inv_SelectedCount(&inv) == 0, "pork consumed");

    /* 非肉類：不吃、不消耗（依序放在第 0／1／2 格） */
    Inv_AddBlock(&inv, BLOCK_STONE);
    inv.selected = 0;
    CHECK(!Player_EatMeat(&pl, &inv), "stone cannot be eaten");
    CHECK(Inv_SelectedCount(&inv) == 1, "stone not consumed");

    Inv_AddBlock(&inv, BLOCK_WOOL);
    inv.selected = 1;
    CHECK(!Player_EatMeat(&pl, &inv), "wool cannot be eaten");
    CHECK(Inv_SelectedCount(&inv) == 1, "wool not consumed");

    Inv_AddBlock(&inv, BLOCK_FEATHER);
    inv.selected = 2;
    CHECK(!Player_EatMeat(&pl, &inv), "feather cannot be eaten");
    CHECK(Inv_SelectedCount(&inv) == 1, "feather not consumed");

    /* NULL 守護：不 crashes、回傳 false */
    CHECK(!Player_EatMeat(NULL, &inv), "NULL player fails");
    CHECK(!Player_EatMeat(&pl, NULL), "NULL inv fails");
}

/* 測試 10：定時補充生成（防滅絕）：
 * 數量低於 MOBS_RESPAWN_MIN 時每隔 MOBS_RESPAWN_INTERVAL 秒於玩家
 * 附近補 1 隻；達到門檻後停止生成 */
static void TestRespawn(void)
{
    printf("TestRespawn...\n");
    BlockWorld *w = BlockWorld_Create();
    /* 生成範圍須覆蓋玩家（8,8）周圍半徑 24 格的補充生成環：
     * chunk -2..2 → 方塊 -32..47 */
    WorldGen_Generate(w, -2, 2, -2, 2);

    /* 找生成點附近的地表作為玩家站立位置 */
    int sy = -1;
    for (int y = MC_CHUNK_HEIGHT - 1; y > 0; y--) {
        u8 id = BlockWorld_Get(w, 8, y, 8);
        const BlockDef *def = Blocks_GetDef(id);
        if (def->solid && !def->transparent) { sy = y; break; }
    }
    CHECK(sy >= 0, "surface exists at spawn point");
    if (sy < 0) { BlockWorld_Destroy(w); return; }

    /* 初始兩隻（低於門檻 MOBS_RESPAWN_MIN=8） */
    MobSystem mobs;
    memset(&mobs, 0, sizeof(mobs));
    mobs.count = 2;
    for (int i = 0; i < 2; i++) {
        mobs.mobs[i].type = MOB_COW;
        Physics_Init(&mobs.mobs[i].body, 5.0f + i, (float)sy + 1.0f, 5.0f);
        Mobs_ApplyTraits(&mobs.mobs[i]);
        mobs.mobs[i].health = 10.0f;
    }
    mobs.respawnTimer = MOBS_RESPAWN_INTERVAL;

    Vector3 playerPos = { 8.5f, (float)sy + 1.0f, 8.5f };

    /* 模擬 36 秒（720 幀 x 0.05 秒）：4 個生成窗口（t=8/16/24/32），
     * 至少補 1 隻、至多補 4 隻（每窗口最多 1 隻） */
    for (int i = 0; i < 720; i++)
        Mobs_Update(&mobs, w, 0.05f, playerPos);
    CHECK(mobs.count >= 3, "respawn adds a mob when below threshold");
    CHECK(mobs.count <= 6, "respawn is rate-limited to one per interval");

    /* 新動物應生成在玩家周圍 10~24 格（方塊取整後 ±1 容忍） */
    bool nearPlayer = false;
    for (int i = 2; i < mobs.count; i++) {
        float dx = mobs.mobs[i].body.pos.x - playerPos.x;
        float dz = mobs.mobs[i].body.pos.z - playerPos.z;
        float d = sqrtf(dx * dx + dz * dz);
        if (d >= 8.0f && d <= 26.0f) nearPlayer = true;
    }
    CHECK(nearPlayer, "respawned mobs spawn near player");

    /* 補滿到門檻（8 隻）：之後模擬 40 秒不該再生成 */
    while (mobs.count < MOBS_RESPAWN_MIN) {
        Mob *m = &mobs.mobs[mobs.count++];
        m->type = MOB_CHICKEN;
        Physics_Init(&m->body, 6.0f, (float)sy + 1.0f, 6.0f);
        Mobs_ApplyTraits(m);
        m->health = 4.0f;
    }
    int before = mobs.count;
    for (int i = 0; i < 800; i++)
        Mobs_Update(&mobs, w, 0.05f, playerPos);
    CHECK(mobs.count == before, "no respawn once at/above threshold");

    BlockWorld_Destroy(w);
}

/* 測試 11：繁殖：同種動物彼此接近且總數未達上限時機率生子；
 * 6 隻不同種填充動物相距遙遠（不滿足配對距離），只有牛對能繁殖，
 * 故新生兒必為牛且總數增加 */
static void TestBreeding(void)
{
    printf("TestBreeding...\n");
    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, -2, 2, -2, 2);

    /* 找牛對站立點 (5,5) 的地表 */
    int sy = -1;
    for (int y = MC_CHUNK_HEIGHT - 1; y > 0; y--) {
        u8 id = BlockWorld_Get(w, 5, y, 5);
        const BlockDef *def = Blocks_GetDef(id);
        if (def->solid && !def->transparent) { sy = y; break; }
    }
    CHECK(sy >= 0, "surface exists for breeding pair");
    if (sy < 0) { BlockWorld_Destroy(w); return; }

    MobSystem mobs;
    memset(&mobs, 0, sizeof(mobs));
    mobs.count = 8;  /* = MOBS_RESPAWN_MIN：不觸發補充生成，只測繁殖 */

    /* 牛對：彼此距離 0.5 ≤ MOBS_BREED_DIST(3.5)；
     * wanderTimer 設超大＋walking=false → 完全靜止，避免漫遊漂離
     * 配對距離導致檢查窗口落空 */
    for (int i = 0; i < 2; i++) {
        mobs.mobs[i].type = MOB_COW;
        Physics_Init(&mobs.mobs[i].body, 5.0f + 0.5f * i,
                     (float)sy + 1.0f, 5.0f);
        Mobs_ApplyTraits(&mobs.mobs[i]);
        mobs.mobs[i].health = 10.0f;
        mobs.mobs[i].wanderTimer = 1e6f;
    }
    /* 6 隻填充動物：分散至遠角（相距 ≥ 28 格，遠超配對門檻），
     * 型別互異相間且靜止，確保不會自行配對 */
    static const int fx[] = { 30, -30, 30, -30, 35, 0 };
    static const int fz[] = { 30, 30, -30, -30, 0, 35 };
    for (int i = 0; i < 6; i++) {
        mobs.mobs[2 + i].type =
            (MobType)(1 + (i % 3));  /* 羊／豬／雞 */
        Physics_Init(&mobs.mobs[2 + i].body,
                     (float)fx[i] + 0.5f, 40.0f, (float)fz[i] + 0.5f);
        Mobs_ApplyTraits(&mobs.mobs[2 + i]);
        mobs.mobs[2 + i].health = 10.0f;
        mobs.mobs[2 + i].wanderTimer = 1e6f;
    }
    mobs.respawnTimer = MOBS_RESPAWN_INTERVAL;
    mobs.breedTimer = MOBS_BREED_INTERVAL;

    Vector3 playerPos = { 8.5f, (float)sy + 1.0f, 8.5f };

    /* 模擬 360 秒（7200 幀 x 0.05 秒）＝ 60 個繁殖檢查窗口，
     * 牛對靜止且每窗口有 25% 成功率：全程失敗機率 0.75^60 ≈ 1e-8 */
    for (int i = 0; i < 7200; i++)
        Mobs_Update(&mobs, w, 0.05f, playerPos);

    CHECK(mobs.count >= 9, "breeding adds a mob for a close same-type pair");
    CHECK(mobs.count <= MOBS_MAX, "breeding respects MOBS_MAX");

    /* 新生兒必與雙親同種（牛）：填充動物相距遙遠不可能繁殖 */
    bool cowBorn = false;
    for (int i = 8; i < mobs.count; i++)
        if (mobs.mobs[i].type == MOB_COW) cowBorn = true;
    CHECK(cowBorn, "offspring is same species as the pair");

    BlockWorld_Destroy(w);
}

/* 測試 12：自動跳上台階：行走中的動物遇到前方 1 格台階會自動起跳
 * 爬上（物理 wantJump），不會卡在高差處；2 格牆則不跳 */
static void TestStepClimb(void)
{
    printf("TestStepClimb...\n");
    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, 0, 0, 0, 0);

    /* 找測試點 (4,4) 的地表 */
    int sy = -1;
    for (int y = MC_CHUNK_HEIGHT - 1; y > 0; y--) {
        u8 id = BlockWorld_Get(w, 4, y, 4);
        const BlockDef *def = Blocks_GetDef(id);
        if (def->solid && !def->transparent) { sy = y; break; }
    }
    CHECK(sy >= 0, "surface exists for step-climb test");
    if (sy < 0) { BlockWorld_Destroy(w); return; }

    /* 整平 x 3..5、z 3..10 的地面至高度 sy 並清空上方；
     * 再由 z=5 起鋪 1 格高平台（z 5..9）：z=5 邊即 1 格台階；
     * 平台遠端 z=10 立 2 格高牆（頂比平台高 2 格）：
     * 牛爬上平台後被牆擋住不會走出邊界，且 2 格牆不該起跳 */
    for (int x = 3; x <= 5; x++) {
        for (int z = 3; z <= 10; z++) {
            BlockWorld_Set(w, x, sy, z, BLOCK_STONE);
            for (int y = sy + 1; y <= sy + 8; y++)
                BlockWorld_Set(w, x, y, z, BLOCK_AIR);
            if (z >= 5 && z <= 9)
                BlockWorld_Set(w, x, sy + 1, z, BLOCK_STONE);
            if (z == 10) {
                BlockWorld_Set(w, x, sy + 2, z, BLOCK_STONE);
                BlockWorld_Set(w, x, sy + 3, z, BLOCK_STONE);
            }
        }
    }

    MobSystem mobs;
    memset(&mobs, 0, sizeof(mobs));
    mobs.count = 1;
    mobs.mobs[0].type = MOB_COW;
    /* 牛站低地 (z=3.5) 面朝 +Z（yaw=0）：前方 z=5 為 1 格台階 */
    Physics_Init(&mobs.mobs[0].body, 4.5f, (float)sy + 1.0f, 3.5f);
    Mobs_ApplyTraits(&mobs.mobs[0]);
    mobs.mobs[0].health = 10.0f;
    mobs.mobs[0].walking = true;
    mobs.mobs[0].yaw = 0.0f;          /* wish = (0,0,1)：直走撞台階 */
    mobs.mobs[0].wanderTimer = 1e6f;  /* 凍結漫遊換向 */
    mobs.respawnTimer = 1e6f;         /* 不觸發補充生成 */
    mobs.breedTimer = 1e6f;           /* 不觸發繁殖 */

    Vector3 playerPos = { 8.5f, (float)sy + 1.0f, 8.5f };

    /* 模擬 10 秒：牛前行、遇台階自動起跳爬上平台，
     * 之後被遠端 2 格牆擋住留在平台上 */
    for (int i = 0; i < 200; i++)
        Mobs_Update(&mobs, w, 0.05f, playerPos);

    CHECK(mobs.mobs[0].body.grounded, "mob stays grounded after climbing");
    CHECK(mobs.mobs[0].body.pos.y >= (float)sy + 2.0f,
          "mob jumps onto a 1-block step");
    CHECK(mobs.mobs[0].body.pos.z > 5.5f,
          "mob makes forward progress past the step");
    CHECK(mobs.mobs[0].body.pos.z < 10.0f,
          "mob does not jump over a 2-block wall");

    BlockWorld_Destroy(w);
}

int main(void)
{
    TestInitEmpty();
    TestAddStack();
    TestStackCap();
    TestConsume();
    TestSaveLoad();
    TestV1Migration();
    TestPlaceableFlags();
    TestMobCombat();
    TestEatMeat();
    TestRespawn();
    TestBreeding();
    TestStepClimb();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}