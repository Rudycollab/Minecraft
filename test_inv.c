/*
 * test_inv.c - 背包（Backpack）＋存檔回合＋合成／燒煉／世界生成單元測試
 *
 * 驗證：
 *   1. 背包初始為空；快捷列初始為空
 *   2. Backpack_Add/Count/Consume：同類堆疊、異類獨立、AIR 與越界忽略
 *   3. 放置消耗：存量遞減、歸零後格子清空由 core 處理
 *   4. 存檔回合（v6）：數量、選取格、背包計數與動物資料完整還原
 *   5. v1/v2/v3 舊存檔移轉：快捷列存量併入背包、無動物資料；
 *      v4 移轉：14 計數（發布格式）直接讀取、34 計數（中間版次
 *      錯位檔）垃圾值歸零、兩種長度皆不合的損壞檔載入失敗；
 *      v5 移轉：34 計數直接讀取、v6 新索引（34–35）恆 0
 *   6. 吃肉：牛肉／豬肉需背包存量才吃並計時，非肉類與空格不吃
 *   7. 動物掉落入背包：Mobs_Damage/Mobs_Kill/Mobs_HitByArrow
 *   8. 動物補充生成：低於門檻定時補充、高於門檻不生成
 *   9. 工作檯合成（素材足夠即產出、不足不消耗、無效索引）
 *  10. 熔爐燒煉（索引式、燃料消耗、不足不消耗）
 *  11. 世界生成（洞穴、四種礦物、岩漿存在）
 */
#include "blocks.h"
#include "save.h"
#include "worldgen.h"
#include "player.h"
#include "mobs.h"
#include "craft.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("  FAIL: %s\n", msg); } \
} while (0)

/* 測試 1：背包與快捷列初始為空 */
static void TestInitEmpty(void)
{
    printf("TestInitEmpty...\n");
    Inventory inv;
    Inv_Init(&inv);
    bool empty = true;
    for (int i = 0; i < INV_SLOT_COUNT; i++)
        if (inv.slots[i] != BLOCK_AIR)
            empty = false;
    CHECK(empty, "inventory should start empty");
    CHECK(Inv_SelectedBlock(&inv) == BLOCK_AIR, "selected should be AIR");

    Backpack bp;
    Backpack_Init(&bp);
    bool bpEmpty = true;
    for (int i = 0; i < BLOCK_ID_COUNT; i++)
        if (bp.counts[i] != 0)
            bpEmpty = false;
    CHECK(bpEmpty, "backpack should start empty");
    CHECK(Backpack_Count(&bp, BLOCK_AIR) == 0, "AIR count should be 0");
}

/* 測試 2：背包增減 */
static void TestBackpackAdd(void)
{
    printf("TestBackpackAdd...\n");
    Backpack bp;
    Backpack_Init(&bp);

    /* 同類堆疊 */
    Backpack_Add(&bp, BLOCK_DIRT);
    Backpack_Add(&bp, BLOCK_DIRT);
    Backpack_Add(&bp, BLOCK_DIRT);
    CHECK(Backpack_Count(&bp, BLOCK_DIRT) == 3, "dirt should stack to 3");

    /* 異類獨立計數 */
    Backpack_Add(&bp, BLOCK_STONE);
    Backpack_Add(&bp, BLOCK_STONE);
    CHECK(Backpack_Count(&bp, BLOCK_STONE) == 2, "stone should be 2");
    CHECK(Backpack_Count(&bp, BLOCK_DIRT) == 3, "dirt count unaffected");

    /* AIR 忽略 */
    Backpack_Add(&bp, BLOCK_AIR);
    CHECK(Backpack_Count(&bp, BLOCK_AIR) == 0, "AIR should never enter backpack");

    /* 無效 ID 忽略（不得越界存取） */
    Backpack_Add(&bp, (BlockID)-1);
    Backpack_Add(&bp, (BlockID)BLOCK_ID_COUNT);
    CHECK(Backpack_Count(&bp, (BlockID)BLOCK_ID_COUNT) == 0,
          "out-of-range ID should be ignored");

    /* Consume：遞減並回傳 true；歸零後回傳 false */
    Backpack_Consume(&bp, BLOCK_STONE);
    CHECK(Backpack_Count(&bp, BLOCK_STONE) == 1, "stone should be 1 after consume");
    CHECK(Backpack_Consume(&bp, BLOCK_STONE), "consume at 1 should succeed");
    CHECK(Backpack_Count(&bp, BLOCK_STONE) == 0, "stone should be 0 after final consume");
    CHECK(!Backpack_Consume(&bp, BLOCK_STONE), "consume at 0 should fail");
    CHECK(Backpack_Count(&bp, BLOCK_STONE) == 0, "count stays 0, never negative");
}

/* 測試 3：存檔回合（v6） */
static void TestSaveRoundTrip(void)
{
    printf("TestSaveRoundTrip...\n");
    const char *path = "test_inv_save.mcworld";

    /* 建立來源世界並修改狀態 */
    BlockWorld *src = BlockWorld_Create();
    WorldGen_Generate(src, -2, 2, -2, 2);
    Player p;
    Player_Init(&p, 3.5f, 12.0f, -4.25f, 90.0f, -15.0f);

    Inventory inv;
    Inv_Init(&inv);
    inv.slots[0] = BLOCK_DIRT;
    inv.slots[4] = BLOCK_WATER;
    inv.selected = 4;

    Backpack bp;
    Backpack_Init(&bp);
    Backpack_Add(&bp, BLOCK_DIRT);
    for (int i = 0; i < 9; i++) Backpack_Add(&bp, BLOCK_DIRT); /* 共 10 個泥土 */
    Backpack_Add(&bp, BLOCK_STONE);
    Backpack_Add(&bp, BLOCK_STONE);
    Backpack_Add(&bp, BLOCK_WATER);
    Backpack_Add(&bp, BLOCK_SAND);
    for (int i = 0; i < 3; i++) Backpack_Add(&bp, BLOCK_SAND);
    /* 新 BlockID（≥14，v5 起計數長度才涵蓋）：確認回合不遺漏 */
    Backpack_Add(&bp, BLOCK_COAL_ORE);
    for (int i = 0; i < 3; i++) Backpack_Add(&bp, BLOCK_DIAMOND);
    /* v6 新增 BlockID（圓石／黑曜石）：確認回合不遺漏 */
    Backpack_Add(&bp, BLOCK_COBBLESTONE);
    for (int i = 0; i < 2; i++) Backpack_Add(&bp, BLOCK_OBSIDIAN);

    /* 世界差異：破壞石、放置泥土（含非 chunk 對齊座標） */
    BlockWorld_Set(src, 1, 5, -1, BLOCK_AIR);
    BlockWorld_Set(src, -3, 7, 2, BLOCK_DIRT);

    /* 動物：固定為牛，射擊命中時死亡掉落牛肉 2 個（供測試 7 一併驗證） */
    MobSystem mobs;
    Mobs_Init(&mobs, src);
    int n0 = mobs.count;
    mobs.mobs[0].type = MOB_COW;
    mobs.mobs[0].health = 2.0f;
    Mobs_HitByArrow(&mobs, 0, 5.0f, &bp);
    CHECK(mobs.count == n0 - 1, "arrow should kill first mob");

    bool saved = Save_Game(path, src, &p, &inv, &bp, &mobs);
    CHECK(saved, "Save_Game should succeed");

    /* 載入到全新世界並比對 */
    BlockWorld *dst = BlockWorld_Create();
    Player p2;
    Inventory inv2;
    Inv_Init(&inv2);
    Backpack bp2;
    Backpack_Init(&bp2);
    MobSystem mobs2;
    bool mobsLoaded = false;
    bool loaded = Load_Game(path, dst, &p2, &inv2, &bp2, &mobs2, &mobsLoaded);
    CHECK(loaded, "Load_Game should succeed");
    CHECK(mobsLoaded, "v6 save should contain mobs");

    CHECK(fabsf(p2.body.pos.x - 3.5f) < 1e-6f &&
          fabsf(p2.body.pos.y - 12.0f) < 1e-6f &&
          fabsf(p2.body.pos.z - -4.25f) < 1e-6f, "player position restored");
    CHECK(fabsf(p2.yaw - 90.0f) < 1e-6f && fabsf(p2.pitch - -15.0f) < 1e-6f,
          "player angles restored");
    CHECK(inv2.selected == 4 && Inv_SelectedBlock(&inv2) == BLOCK_WATER,
          "selected slot restored");
    CHECK(inv2.slots[0] == BLOCK_DIRT, "slot assignment restored");

    /* 背包計數完整還原（含掉落入包的牛肉） */
    CHECK(Backpack_Count(&bp2, BLOCK_DIRT) == 10, "dirt counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_STONE) == 2, "stone counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_SAND) == 4, "sand counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_COAL_ORE) == 1, "coal ore counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_DIAMOND) == 3, "diamond counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_COBBLESTONE) == 1, "cobblestone counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_OBSIDIAN) == 2, "obsidian counts restored");
    CHECK(Backpack_Count(&bp2, BLOCK_AIR) == 0, "AIR never in backpack");

    /* 世界差異還原 */
    CHECK(BlockWorld_Get(dst, 1, 5, -1) == BLOCK_AIR, "broken block restored");
    CHECK(BlockWorld_Get(dst, -3, 7, 2) == BLOCK_DIRT, "placed block restored");

    /* 動物數量與位置 */
    CHECK(mobs2.count == n0 - 1, "mob count restored");
    CHECK(fabsf(mobs2.mobs[0].body.pos.x - mobs.mobs[0].body.pos.x) < 1e-6f &&
          fabsf(mobs2.mobs[0].body.pos.z - mobs.mobs[0].body.pos.z) < 1e-6f,
          "mob positions restored");

    /* 測試 7：動物掉落入背包（牛肉已於上方箭矢擊殺時入包） */
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 2, "mob drop should enter backpack");
    CHECK(Backpack_Count(&bp2, BLOCK_BEEF) == 2, "mob drops restored via save");

    /* 覆寫已存在的存檔檔（Windows rename() 不覆既有目標檔的回歸測試）：
     * 修改背包後再存同一路徑，須成功且讀回更新後的數值 */
    Backpack_Add(&bp, BLOCK_DIRT);
    bool saved2 = Save_Game(path, src, &p, &inv, &bp, &mobs);
    CHECK(saved2, "Save_Game should succeed over existing file");
    if (saved2) {
        BlockWorld *dst3 = BlockWorld_Create();
        Player p3;
        Inventory inv3;
        Inv_Init(&inv3);
        Backpack bp3;
        Backpack_Init(&bp3);
        MobSystem mobs3;
        bool ml3 = false;
        bool loaded3 = Load_Game(path, dst3, &p3, &inv3, &bp3, &mobs3, &ml3);
        CHECK(loaded3, "overwritten save should load");
        CHECK(Backpack_Count(&bp3, BLOCK_DIRT) == 11,
              "overwritten save has updated dirt count");
        BlockWorld_Destroy(dst3);
    }

    BlockWorld_Destroy(src);
    BlockWorld_Destroy(dst);
    remove(path);
}

/* 測試 4：v3 舊存檔（無背包段）移轉：快捷列各格數量併入背包 */
static void TestMigrateV3(void)
{
    printf("TestMigrateV3...\n");
    const char *path = "test_inv_mig.mcworld";

    /* 依 v3 格式手動組合存檔：
     * magic→ver→玩家 5 float→slots u8×9→counts i32×9→selected
     * →delta 筆數(0)→動物數量(1)＋10 欄位 */
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL, "open for v3 fixture");
    if (f) {
        u32 magic = 0x4D435356u;   /* "MCSV" */
        u32 ver = 3;
        float px = 1.0f, py = 2.0f, pz = 3.0f, yaw = 0.0f, pitch = 0.0f;
        fwrite(&magic, sizeof(magic), 1, f);
        fwrite(&ver, sizeof(ver), 1, f);
        fwrite(&px, sizeof(px), 1, f);
        fwrite(&py, sizeof(py), 1, f);
        fwrite(&pz, sizeof(pz), 1, f);
        fwrite(&yaw, sizeof(yaw), 1, f);
        fwrite(&pitch, sizeof(pitch), 1, f);
        u8 slots[9] = { 0 };
        slots[0] = (u8)BLOCK_DIRT;   /* 泥土 ×5 */
        slots[1] = (u8)BLOCK_STONE;  /* Stone ×2 */
        fwrite(slots, 1, 9, f);
        i32 counts[9] = { 5, 2, 0, 0, 0, 0, 0, 0, 0 };
        fwrite(counts, sizeof(counts), 1, f);
        i32 sel = 0;
        fwrite(&sel, sizeof(sel), 1, f);
        /* delta：無差異 */
        u32 nd = 0;
        fwrite(&nd, sizeof(nd), 1, f);
        /* 動物：1 隻牛（10 欄位） */
        u32 nm = 1;
        fwrite(&nm, sizeof(nm), 1, f);
        u8    t   = (u8)MOB_COW;
        u8    wk  = 0;
        float mx = 5.0f, my = 6.0f, mz = 7.0f;
        float myaw = 0.0f, mh = 10.0f;
        float wp = 0.0f, wt = 0.0f, st = 0.0f;
        fwrite(&t,  1, 1, f);
        fwrite(&mx, sizeof(mx), 1, f);
        fwrite(&my, sizeof(my), 1, f);
        fwrite(&mz, sizeof(mz), 1, f);
        fwrite(&myaw, sizeof(myaw), 1, f);
        fwrite(&mh, sizeof(mh), 1, f);
        fwrite(&wk, 1, 1, f);
        fwrite(&wp, sizeof(wp), 1, f);
        fwrite(&wt, sizeof(wt), 1, f);
        fwrite(&st, sizeof(st), 1, f);
        fclose(f);
    }

    BlockWorld *w = BlockWorld_Create();
    Player p;
    Inventory inv;
    Inv_Init(&inv);
    Backpack bp;
    Backpack_Init(&bp);
    MobSystem mobs;
    bool mobsLoaded = false;
    bool loaded = Load_Game(path, w, &p, &inv, &bp, &mobs, &mobsLoaded);
    CHECK(loaded, "v3 save should load with migration");
    CHECK(mobsLoaded, "v3 save has mob data");
    CHECK(Inv_SelectedBlock(&inv) == BLOCK_DIRT, "slot restored");
    /* v3 無背包段：快捷列各格數量移轉入背包 */
    CHECK(Backpack_Count(&bp, BLOCK_DIRT) == 5, "v3 dirt counts migrated");
    CHECK(Backpack_Count(&bp, BLOCK_STONE) == 2, "v3 stone counts migrated");
    CHECK(Backpack_Count(&bp, BLOCK_AIR) == 0, "AIR never in backpack");
    CHECK(mobs.count == 1 && mobs.mobs[0].type == MOB_COW,
          "mob restored from v3");
    BlockWorld_Destroy(w);
    remove(path);
}

/* 測試 4b：v1 舊存檔（無數量欄）移轉：非空格數量視為 1、無動物 */
static void TestMigrateV1(void)
{
    printf("TestMigrateV1...\n");
    const char *path = "test_inv_mig1.mcworld";

    FILE *f = fopen(path, "wb");
    CHECK(f != NULL, "open for v1 fixture");
    if (f) {
        u32 magic = 0x4D435356u;
        u32 ver = 1;
        float px = 0.0f, py = 0.0f, pz = 0.0f, yaw = 0.0f, pitch = 0.0f;
        fwrite(&magic, sizeof(magic), 1, f);
        fwrite(&ver, sizeof(ver), 1, f);
        fwrite(&px, sizeof(px), 1, f);
        fwrite(&py, sizeof(py), 1, f);
        fwrite(&pz, sizeof(pz), 1, f);
        fwrite(&yaw, sizeof(yaw), 1, f);
        fwrite(&pitch, sizeof(pitch), 1, f);
        u8 slots[9] = { 0 };
        slots[2] = (u8)BLOCK_SAND;   /* v1：非空格數量視為 1 */
        fwrite(slots, 1, 9, f);
        i32 sel = 2;
        fwrite(&sel, sizeof(sel), 1, f);
        u32 nd = 0;
        fwrite(&nd, sizeof(nd), 1, f);
        fclose(f);
    }

    BlockWorld *w = BlockWorld_Create();
    Player p;
    Inventory inv;
    Inv_Init(&inv);
    Backpack bp;
    Backpack_Init(&bp);
    MobSystem mobs;
    bool mobsLoaded = true;
    bool loaded = Load_Game(path, w, &p, &inv, &bp, &mobs, &mobsLoaded);
    CHECK(loaded, "v1 save should load with migration");
    CHECK(!mobsLoaded, "v1 has no mob data");
    CHECK(Backpack_Count(&bp, BLOCK_SAND) == 1, "v1 count treated as 1");
    BlockWorld_Destroy(w);
    remove(path);
}

/* ---- v4/v5 移轉 fixture helper（共用） ---- */

/* 前導段：magic→ver→玩家 5 float→slots u8×9→selected i32 */
static void WriteV4Header(FILE *f, u32 ver)
{
    u32 magic = 0x4D435356u;   /* "MCSV" */
    float px = 1.0f, py = 2.0f, pz = 3.0f, yaw = 0.0f, pitch = 0.0f;
    fwrite(&magic, sizeof(magic), 1, f);
    fwrite(&ver, sizeof(ver), 1, f);
    fwrite(&px, sizeof(px), 1, f);
    fwrite(&py, sizeof(py), 1, f);
    fwrite(&pz, sizeof(pz), 1, f);
    fwrite(&yaw, sizeof(yaw), 1, f);
    fwrite(&pitch, sizeof(pitch), 1, f);
    u8 slots[9] = { 0 };
    slots[0] = (u8)BLOCK_DIRT;   /* 泥土：快捷列還原測試用 */
    fwrite(slots, 1, 9, f);
    i32 sel = 0;
    fwrite(&sel, sizeof(sel), 1, f);
}

/* 尾段：delta 筆數(0)＋動物 1 隻牛（34 bytes） */
static void WriteV4Tail(FILE *f)
{
    u32 nd = 0;
    fwrite(&nd, sizeof(nd), 1, f);
    u32 nm = 1;
    fwrite(&nm, sizeof(nm), 1, f);
    u8  t  = (u8)MOB_COW;
    u8  wk = 0;
    float mx = 5.0f, my = 6.0f, mz = 7.0f;
    float myaw = 0.0f, mh = 10.0f;
    float wp = 0.0f, wt = 0.0f, st = 0.0f;
    fwrite(&t,  1, 1, f);
    fwrite(&mx, sizeof(mx), 1, f);
    fwrite(&my, sizeof(my), 1, f);
    fwrite(&mz, sizeof(mz), 1, f);
    fwrite(&myaw, sizeof(myaw), 1, f);
    fwrite(&mh, sizeof(mh), 1, f);
    fwrite(&wk, 1, 1, f);
    fwrite(&wp, sizeof(wp), 1, f);
    fwrite(&wt, sizeof(wt), 1, f);
    fwrite(&st, sizeof(st), 1, f);
}

/* 測試 4c：v4 存檔移轉（背包計數長度錯位修復的回歸測試）
 *
 * 背景：v4 發布時 BlockID 列舉僅 14 項（索引 0–13）；其後列舉
 * 擴充而未升存檔版號，中間版次以 v4 之名寫出 34 個計數，並把
 * 錯位讀到的垃圾值持久化回磁碟。載入端須：
 *   (a) 真 14 計數檔（發布格式）：直接讀取，新索引恆 0
 *   (b) 34 計數損壞檔（結構合法到 EOF、尾段為垃圾值）：
 *       垃圾歸零、前 14 個計數保留
 *   (c) 兩種候選長度皆不合的損壞檔：載入失敗 */
#define TEST_V4_COUNTS 14   /* v4 發布時的 BLOCK_ID_COUNT */

static void TestMigrateV4(void)
{
    printf("TestMigrateV4...\n");

    /* (a) 真 14 計數 v4 檔 */
    {
        const char *path = "test_inv_v4a.mcworld";
        FILE *f = fopen(path, "wb");
        CHECK(f != NULL, "open for v4-14 fixture");
        if (f) {
            WriteV4Header(f, 4);
            i32 counts[TEST_V4_COUNTS];
            memset(counts, 0, sizeof(counts));
            counts[BLOCK_DIRT] = 7;
            counts[BLOCK_STONE] = 3;
            fwrite(counts, sizeof(counts), 1, f);
            WriteV4Tail(f);
            fclose(f);
        }
        BlockWorld *w = BlockWorld_Create();
        Player p;
        Inventory inv;
        Inv_Init(&inv);
        Backpack bp;
        Backpack_Init(&bp);
        MobSystem mobs;
        bool mobsLoaded = false;
        bool loaded = Load_Game(path, w, &p, &inv, &bp, &mobs, &mobsLoaded);
        CHECK(loaded, "v4 (14 counts) should load");
        CHECK(Backpack_Count(&bp, BLOCK_DIRT) == 7, "v4-14 dirt preserved");
        CHECK(Backpack_Count(&bp, BLOCK_STONE) == 3, "v4-14 stone preserved");
        bool newZero = true;
        for (int i = TEST_V4_COUNTS; i < BLOCK_ID_COUNT; i++)
            if (Backpack_Count(&bp, (BlockID)i) != 0) newZero = false;
        CHECK(newZero, "v4-14 new indices stay zero");
        CHECK(Inv_SelectedBlock(&inv) == BLOCK_DIRT, "v4-14 slot restored");
        CHECK(mobsLoaded && mobs.count == 1 && mobs.mobs[0].type == MOB_COW,
              "v4-14 mob restored");
        BlockWorld_Destroy(w);
        remove(path);
    }

    /* (b) 34 計數損壞檔：結構合法到 EOF，索引 ≥14 為錯位垃圾值
     *     （數值取實際損壞檔 world.sav 中觀察到的樣本） */
    {
        const char *path = "test_inv_v4b.mcworld";
        FILE *f = fopen(path, "wb");
        CHECK(f != NULL, "open for v4-34 corrupt fixture");
        if (f) {
            WriteV4Header(f, 4);
            i32 counts[BLOCK_ID_COUNT];
            memset(counts, 0, sizeof(counts));
            counts[BLOCK_DIRT] = 7;      /* 前 14 項為真實資料 */
            counts[BLOCK_STONE] = 3;
            counts[14] = 34576;          /* 錯位垃圾值（真實樣本） */
            counts[19] = 511;
            counts[22] = 196607;
            counts[25] = 67108863;
            counts[27] = 16777215;
            counts[29] = 4;
            counts[32] = 1535;
            fwrite(counts, sizeof(counts), 1, f);
            WriteV4Tail(f);
            fclose(f);
        }
        BlockWorld *w = BlockWorld_Create();
        Player p;
        Inventory inv;
        Inv_Init(&inv);
        Backpack bp;
        Backpack_Init(&bp);
        MobSystem mobs;
        bool mobsLoaded = false;
        bool loaded = Load_Game(path, w, &p, &inv, &bp, &mobs, &mobsLoaded);
        CHECK(loaded, "v4 corrupt (34 counts) should load");
        CHECK(Backpack_Count(&bp, BLOCK_DIRT) == 7, "v4-34 dirt preserved");
        CHECK(Backpack_Count(&bp, BLOCK_STONE) == 3, "v4-34 stone preserved");
        bool junkZeroed = true;
        for (int i = TEST_V4_COUNTS; i < BLOCK_ID_COUNT; i++)
            if (Backpack_Count(&bp, (BlockID)i) != 0) junkZeroed = false;
        CHECK(junkZeroed, "v4-34 garbage counts zeroed");
        CHECK(mobsLoaded && mobs.count == 1, "v4-34 tail sections intact");
        BlockWorld_Destroy(w);
        remove(path);
    }

    /* (c) 兩種候選長度皆不合：寫 20 個計數＋少量垃圾尾 bytes。
     *     n=14 解讀時第 15 個計數（0x41414141）會被當成 delta 筆數
     *     → 區段長度遠超過檔案；n=34 解讀時檔案太短。皆不合 → 失敗 */
    {
        const char *path = "test_inv_v4c.mcworld";
        FILE *f = fopen(path, "wb");
        CHECK(f != NULL, "open for v4 broken fixture");
        if (f) {
            WriteV4Header(f, 4);
            i32 counts[20];
            memset(counts, 0, sizeof(counts));
            counts[BLOCK_DIRT] = 7;
            counts[14] = 0x41414141;   /* n=14 時被誤讀為 delta 筆數 */
            fwrite(counts, sizeof(counts), 1, f);
            u8 junk[16] = { 0 };       /* 垃圾尾：確保 n=34 也太短 */
            fwrite(junk, 1, sizeof(junk), f);
            fclose(f);
        }
        BlockWorld *w = BlockWorld_Create();
        Player p;
        Inventory inv;
        Inv_Init(&inv);
        Backpack bp;
        Backpack_Init(&bp);
        MobSystem mobs;
        bool mobsLoaded = true;
        bool loaded = Load_Game(path, w, &p, &inv, &bp, &mobs, &mobsLoaded);
        CHECK(!loaded, "v4 with no fitting length should fail to load");
        BlockWorld_Destroy(w);
        remove(path);
    }
}

/* 測試 4d：v5 存檔移轉（計數長度 34 → 36）
 *
 * v5 發布時 BlockID 列舉 34 項（索引 0–33）；v6 新增圓石（34）
 * 與黑曜石（35）。載入 v5 時前 34 筆計數原樣保留，
 * 索引 34–35（v6 新增）恆 0 */
#define TEST_V5_COUNTS 34   /* v5 發布時的 BLOCK_ID_COUNT */

static void TestMigrateV5(void)
{
    printf("TestMigrateV5...\n");
    const char *path = "test_inv_v5.mcworld";
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL, "open for v5 fixture");
    if (f) {
        WriteV4Header(f, 5);
        i32 counts[TEST_V5_COUNTS];
        memset(counts, 0, sizeof(counts));
        counts[BLOCK_DIRT] = 7;
        counts[BLOCK_STONE] = 3;
        counts[BLOCK_COAL_ORE] = 2;
        fwrite(counts, sizeof(counts), 1, f);
        WriteV4Tail(f);
        fclose(f);
    }
    BlockWorld *w = BlockWorld_Create();
    Player p;
    Inventory inv;
    Inv_Init(&inv);
    Backpack bp;
    Backpack_Init(&bp);
    MobSystem mobs;
    bool mobsLoaded = false;
    bool loaded = Load_Game(path, w, &p, &inv, &bp, &mobs, &mobsLoaded);
    CHECK(loaded, "v5 save should load");
    CHECK(Backpack_Count(&bp, BLOCK_DIRT) == 7, "v5 dirt preserved");
    CHECK(Backpack_Count(&bp, BLOCK_STONE) == 3, "v5 stone preserved");
    CHECK(Backpack_Count(&bp, BLOCK_COAL_ORE) == 2, "v5 coal ore preserved");
    CHECK(Backpack_Count(&bp, BLOCK_COBBLESTONE) == 0,
          "v5 cobblestone stays zero");
    CHECK(Backpack_Count(&bp, BLOCK_OBSIDIAN) == 0,
          "v5 obsidian stays zero");
    CHECK(Inv_SelectedBlock(&inv) == BLOCK_DIRT, "v5 slot restored");
    CHECK(mobsLoaded && mobs.count == 1 && mobs.mobs[0].type == MOB_COW,
          "v5 mob restored");
    BlockWorld_Destroy(w);
    remove(path);
}

/* 測試 5：吃肉（需背包存量；成功獲得跑速加成計時） */
static void TestEatMeat(void)
{
    printf("TestEatMeat...\n");
    Player p;
    Player_Init(&p, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f);

    Inventory inv;
    Inv_Init(&inv);
    Backpack bp;
    Backpack_Init(&bp);

    /* 非肉類不吃 */
    inv.slots[0] = BLOCK_DIRT;
    inv.selected = 0;
    Backpack_Add(&bp, BLOCK_DIRT);
    CHECK(!Player_EatMeat(&p, &inv, &bp), "dirt should not be eaten");
    CHECK(p.speedTimer <= 0.0f, "no speed boost for dirt");

    /* 空格不吃 */
    inv.selected = 1;
    CHECK(!Player_EatMeat(&p, &inv, &bp), "empty slot should not be eaten");

    /* 牛肉需背包存量：存量 0 不吃 */
    inv.slots[2] = BLOCK_BEEF;
    inv.selected = 2;
    CHECK(!Player_EatMeat(&p, &inv, &bp), "beef without stock should not be eaten");
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 0, "no stock consumed");
    CHECK(p.speedTimer <= 0.0f, "no speed boost without eating");

    /* 背包有牛肉：吃後扣背包並啟動跑速計時 */
    Backpack_Add(&bp, BLOCK_BEEF);
    Backpack_Add(&bp, BLOCK_BEEF);
    p.speedTimer = 0.0f;
    CHECK(Player_EatMeat(&p, &inv, &bp), "beef should be eaten");
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 1, "eat should consume backpack beef");
    CHECK(p.speedTimer > 0.0f, "speed boost timer should start");

    /* 重吃重新計時（不疊加）且再扣一份存量 */
    float first = p.speedTimer;
    CHECK(Player_EatMeat(&p, &inv, &bp), "second beef should be eaten");
    CHECK(p.speedTimer > 0.0f && p.speedTimer <= first,
          "re-eat resets timer without stacking");
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 0, "second eat consumes another");
}

/* 測試 6：動物傷害／擊殺掉落入背包 */
static void TestMobDrops(void)
{
    printf("TestMobDrops...\n");
    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, -2, 2, -2, 2);
    MobSystem mobs;
    Mobs_Init(&mobs, w);
    Backpack bp;
    Backpack_Init(&bp);

    int n = mobs.count;
    CHECK(n > 0, "world should spawn mobs");
    mobs.mobs[0].type = MOB_COW;   /* 固定掉落物：牛肉 ×2 */

    /* 重傷但未死：不掉落 */
    mobs.mobs[0].health = 5.0f;
    Mobs_Damage(&mobs, 0, 3.0f, &bp);
    CHECK(mobs.count == n, "mob survives low damage");
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 0, "no drop while alive");

    /* 補刀擊殺：掉落入背包 */
    Mobs_Damage(&mobs, 0, 100.0f, &bp);
    CHECK(mobs.count == n - 1, "mob should die");
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 2, "kill should drop 2 beef");

    /* NULL 背包：擊殺不掉落也不崩潰（索引無效時安全無操作） */
    int before = Backpack_Count(&bp, BLOCK_BEEF);
    Mobs_Damage(&mobs, 0, 100.0f, NULL);
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == before, "NULL backpack is safe");

    BlockWorld_Destroy(w);
}

/* 測試 7：動物補充生成（低於門檻定時補充、高於門檻不生成） */
static void TestMobRefill(void)
{
    printf("TestMobRefill...\n");
    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, -2, 2, -2, 2);
    MobSystem mobs;
    Mobs_Init(&mobs, w);
    int initial = mobs.count;
    CHECK(initial > 0, "world should spawn initial mobs");

    /* 補充生成：數量大降至門檻（8）以下，計時器快到期時
     * 一次 Mobs_Update（dt 已被內部夾為 0.05s）即嘗試補充 1 隻 */
    mobs.count = 2;
    mobs.respawnTimer = 0.01f;
    Mobs_Update(&mobs, w, 0.05f, (Vector3){ 0.0f, 0.0f, 0.0f });
    CHECK(mobs.count == 3, "one mob should respawn below threshold");

    /* 高於（含等於）門檻不生成 */
    mobs.count = MOBS_RESPAWN_MIN;   /* 前 8 隻均為 Mobs_Init 所生，合法 */
    mobs.respawnTimer = 0.0f;
    Mobs_Update(&mobs, w, 0.05f, (Vector3){ 0.0f, 0.0f, 0.0f });
    CHECK(mobs.count == MOBS_RESPAWN_MIN, "no refill when at/above threshold");

    BlockWorld_Destroy(w);
}

/* 測試 9：工作檯合成（素材足夠即產出、不足不消耗、無效索引） */
static void TestCrafting(void)
{
    printf("TestCrafting...\n");
    CHECK(Craft_RecipeCount() == 10, "10 crafting recipes defined");

    /* 配方 0：1 木頭 -> 4 木棒 */
    Backpack bp;
    Backpack_Init(&bp);
    Backpack_Add(&bp, BLOCK_WOOD);
    CHECK(Craft_TryCraft(&bp, 0), "craft sticks with 1 wood");
    CHECK(Backpack_Count(&bp, BLOCK_WOOD) == 0, "wood consumed");
    CHECK(Backpack_Count(&bp, BLOCK_STICK) == 4, "4 sticks produced");

    /* 素材不足：不消耗任何東西 */
    Backpack bp2;
    Backpack_Init(&bp2);
    Backpack_Add(&bp2, BLOCK_WOOD);   /* 只有 1 木頭，火把需 1 煤＋1 木棒 */
    CHECK(!Craft_TryCraft(&bp2, 2), "craft fails without materials");
    CHECK(Backpack_Count(&bp2, BLOCK_WOOD) == 1, "failed craft consumes nothing");

    /* 無效索引 */
    CHECK(!Craft_TryCraft(&bp, -1), "negative recipe index rejected");
    CHECK(!Craft_TryCraft(&bp, 999), "out-of-range recipe index rejected");

    /* 配方內容查詢：配方 3（熔爐：8 石頭） */
    CraftInput inputs[CRAFT_MAX_INPUTS];
    BlockID outId;
    int outCount;
    int n = Craft_GetRecipe(3, inputs, CRAFT_MAX_INPUTS, &outId, &outCount);
    CHECK(n == 1 && inputs[0].id == BLOCK_STONE && inputs[0].count == 8,
          "recipe 3 needs 8 stone");
    CHECK(outId == BLOCK_FURNACE && outCount == 1,
          "recipe 3 outputs 1 furnace");
    CHECK(Craft_GetRecipe(-1, inputs, CRAFT_MAX_INPUTS, &outId, &outCount) == 0,
          "invalid recipe query returns 0");

    /* 多素材配方：木鎬＝3 木頭＋2 木棒 */
    Backpack bp3;
    Backpack_Init(&bp3);
    for (int i = 0; i < 3; i++) Backpack_Add(&bp3, BLOCK_WOOD);
    for (int i = 0; i < 2; i++) Backpack_Add(&bp3, BLOCK_STICK);
    CHECK(Craft_TryCraft(&bp3, 4), "craft wooden pickaxe");
    CHECK(Backpack_Count(&bp3, BLOCK_WOODEN_PICKAXE) == 1,
          "wooden pickaxe produced");
    CHECK(Backpack_Count(&bp3, BLOCK_WOOD) == 0 && Backpack_Count(&bp3, BLOCK_STICK) == 0,
          "pickaxe materials consumed");
}

/* 測試 10：熔爐燒煉（索引式、燃料消耗、不足不消耗） */
static void TestSmelting(void)
{
    printf("TestSmelting...\n");
    CHECK(Smelt_RecipeCount() == 4, "4 smelting recipes defined");

    /* 烤牛肉：牛肉＋煤炭 -> 烤牛肉，煤炭消耗 */
    Backpack bp;
    Backpack_Init(&bp);
    Backpack_Add(&bp, BLOCK_BEEF);
    Backpack_Add(&bp, BLOCK_COAL);
    CHECK(Smelt_TrySmelt(&bp, 0), "smelt beef");
    CHECK(Backpack_Count(&bp, BLOCK_COOKED_BEEF) == 1, "cooked beef produced");
    CHECK(Backpack_Count(&bp, BLOCK_BEEF) == 0, "beef consumed");
    CHECK(Backpack_Count(&bp, BLOCK_COAL) == 0, "coal fuel consumed");

    /* 無燃料：不消耗任何東西 */
    Backpack bp2;
    Backpack_Init(&bp2);
    Backpack_Add(&bp2, BLOCK_BEEF);
    CHECK(!Smelt_TrySmelt(&bp2, 0), "smelt fails without fuel");
    CHECK(Backpack_Count(&bp2, BLOCK_BEEF) == 1, "no-fuel smelt consumes nothing");

    /* 索引與素材不符：有牛肉但燒鐵礦配方 -> 失敗 */
    Backpack bp3;
    Backpack_Init(&bp3);
    Backpack_Add(&bp3, BLOCK_BEEF);
    Backpack_Add(&bp3, BLOCK_COAL);
    CHECK(!Smelt_TrySmelt(&bp3, 2), "wrong recipe index fails");
    CHECK(Backpack_Count(&bp3, BLOCK_BEEF) == 1 && Backpack_Count(&bp3, BLOCK_COAL) == 1,
          "wrong-index smelt consumes nothing");

    /* 煉鐵：鐵礦＋煤炭 -> 鐵錠 */
    Backpack bp4;
    Backpack_Init(&bp4);
    Backpack_Add(&bp4, BLOCK_IRON_ORE);
    Backpack_Add(&bp4, BLOCK_COAL);
    CHECK(Smelt_TrySmelt(&bp4, 2), "smelt iron ore");
    CHECK(Backpack_Count(&bp4, BLOCK_IRON_INGOT) == 1, "iron ingot produced");

    /* 無效索引 */
    CHECK(!Smelt_TrySmelt(&bp4, -1), "negative smelt index rejected");
    CHECK(!Smelt_TrySmelt(&bp4, 99), "out-of-range smelt index rejected");
}

/* 測試 11：世界生成（洞穴、四種礦物、岩漿存在於洞穴區） */
static void TestWorldGenCaves(void)
{
    printf("TestWorldGenCaves...\n");
    BlockWorld *w = BlockWorld_Create();
    WorldGen_Generate(w, 0, 3, 0, 3);   /* 64x64 區塊 */

    int coal = 0, iron = 0, gold = 0, diamond = 0, lava = 0, caveAir = 0;
    for (int x = 0; x < 64; x++) {
        for (int z = 0; z < 64; z++) {
            for (int y = 0; y < MC_CHUNK_HEIGHT; y++) {
                BlockID id = BlockWorld_Get(w, x, y, z);
                switch (id) {
                    case BLOCK_COAL_ORE:    coal++; break;
                    case BLOCK_IRON_ORE:    iron++; break;
                    case BLOCK_GOLD_ORE:    gold++; break;
                    case BLOCK_DIAMOND_ORE: diamond++; break;
                    case BLOCK_LAVA:        lava++; break;
                    case BLOCK_AIR:
                        /* 洞穴：y<10 且上方為實心方塊的空氣格 */
                        if (y < 10) {
                            BlockID above = BlockWorld_Get(w, x, y + 1, z);
                            if (above != BLOCK_AIR && above != BLOCK_WATER)
                                caveAir++;
                        }
                        break;
                    default: break;
                }
            }
        }
    }

    CHECK(coal > 0,    "coal ore generated");
    CHECK(iron > 0,    "iron ore generated");
    CHECK(gold > 0,    "gold ore generated");
    CHECK(diamond > 0, "diamond ore generated");
    CHECK(coal > iron && iron > gold && gold > diamond,
          "ore rarity order: coal > iron > gold > diamond");
    CHECK(lava > 0,    "lava generated in caves");
    CHECK(caveAir > 0, "cave air pockets generated");

    BlockWorld_Destroy(w);
}

int main(void)
{
    TestInitEmpty();
    TestBackpackAdd();
    TestSaveRoundTrip();
    TestMigrateV3();
    TestMigrateV1();
    TestMigrateV4();
    TestMigrateV5();
    TestEatMeat();
    TestMobDrops();
    TestMobRefill();
    TestCrafting();
    TestSmelting();
    TestWorldGenCaves();
    printf("inv tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}