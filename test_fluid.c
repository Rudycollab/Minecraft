/*
 * test_fluid.c - 流體模擬單元測試
 *
 * 驗證：
 *   1. 水向下流動（下方為空氣）
 *   2. 水平擴散且水位衰減（8→7→...→1）
 *   3. 退水級聯（移除源頭後水消失）
 *   4. 無無限淹水（無補給規則）
 *   5. 世界邊界限制
 *   6. NULL 參數與越界座標不崩潰
 *   7. 岩漿水平擴散（距離 3 即止，比水短）與向下流動
 *   8. 水＋岩漿反應：源頭岩漿遇水→黑曜石；流動岩漿遇水→圓石；水保留
 *   9. 點燃：可燃方塊（木頭）相鄰岩漿倒數後消失；石頭不受影響
 */
#include "fluid.h"
#include "blocks.h"
#include <stdio.h>
#include <stdlib.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("  FAIL: %s\n", msg); } \
} while (0)

/* 執行 n 幀模擬（每幀呼叫 Fluid_Update） */
static void RunFrames(Fluid *f, BlockWorld *w, int n)
{
    for (int i = 0; i < n; i++)
        Fluid_Update(f, w, NULL);
}

/* 測試 1：水向下流動 */
static void TestFlowDown(void)
{
    printf("TestFlowDown...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* 在 (0,10,0) 放水源，下方 (0,9,0) 為空氣 */
    BlockWorld_Set(w, 0, 10, 0, BLOCK_WATER);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 60);

    CHECK(BlockWorld_Get(w, 0, 9, 0) == BLOCK_WATER, "water should flow down");
    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_WATER, "source should remain");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 2：水平擴散且水位衰減 */
static void TestHorizontalSpread(void)
{
    printf("TestHorizontalSpread...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* 水源在 (0,10,0)，下方有地板（石頭）防止向下流 */
    BlockWorld_Set(w, 0, 9, 0, BLOCK_STONE);
    BlockWorld_Set(w, 0, 10, 0, BLOCK_WATER);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 120);

    /* 水源應保持，相鄰應有水（水平擴散） */
    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_WATER, "source remains");
    CHECK(BlockWorld_Get(w, 1, 10, 0) == BLOCK_WATER, "spreads +x");
    CHECK(BlockWorld_Get(w, -1, 10, 0) == BLOCK_WATER, "spreads -x");
    CHECK(BlockWorld_Get(w, 0, 10, 1) == BLOCK_WATER, "spreads +z");
    CHECK(BlockWorld_Get(w, 0, 10, -1) == BLOCK_WATER, "spreads -z");

    /* 遠處（距離 > 7）不應該有水（水位衰減至 1 停止） */
    CHECK(BlockWorld_Get(w, 8, 10, 0) == BLOCK_AIR, "no spread beyond level 1");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 3：退水級聯（移除源頭後水消失） */
static void TestRecede(void)
{
    printf("TestRecede...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* 建立水源＋水平擴散 */
    BlockWorld_Set(w, 0, 9, 0, BLOCK_STONE);
    BlockWorld_Set(w, 0, 10, 0, BLOCK_WATER);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 120);

    /* 確認有擴散的水 */
    bool hasSpread = BlockWorld_Get(w, 1, 10, 0) == BLOCK_WATER;
    CHECK(hasSpread, "water spread before removal");

    /* 移除源頭 */
    BlockWorld_Set(w, 0, 10, 0, BLOCK_AIR);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 300);

    /* 所有水應消失（無源頭補給，水位 < 8 且無更高相鄰 → 移除） */
    CHECK(BlockWorld_Get(w, 1, 10, 0) == BLOCK_AIR, "spread water recedes");
    CHECK(BlockWorld_Get(w, 2, 10, 0) == BLOCK_AIR, "far water recedes");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 4：無無限淹水（無補給規則） */
static void TestNoInfiniteFlood(void)
{
    printf("TestNoInfiniteFlood...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* 水源在 (0,10,0)，周圍全空氣，地板防止向下流 */
    for (int x = -20; x <= 20; x++)
        for (int z = -20; z <= 20; z++)
            BlockWorld_Set(w, x, 9, z, BLOCK_STONE);
    BlockWorld_Set(w, 0, 10, 0, BLOCK_WATER);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 300);

    /* 水應只擴散到距離 7（水位 8→1），不超過 */
    CHECK(BlockWorld_Get(w, 7, 10, 0) == BLOCK_WATER, "reaches distance 7");
    CHECK(BlockWorld_Get(w, 8, 10, 0) == BLOCK_AIR, "stops at distance 8");
    CHECK(BlockWorld_Get(w, 15, 10, 0) == BLOCK_AIR, "no infinite flood");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 5：世界邊界限制 */
static void TestWorldBounds(void)
{
    printf("TestWorldBounds...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* 在邊界附近放水（x = MC_WORLD_RADIUS * MC_CHUNK_SIZE - 1 = 63） */
    int bx = MC_WORLD_RADIUS * MC_CHUNK_SIZE - 1;  /* 63 */
    BlockWorld_Set(w, bx, 9, 0, BLOCK_STONE);
    BlockWorld_Set(w, bx, 10, 0, BLOCK_WATER);
    Fluid_Notify(f, w, bx, 10, 0);
    RunFrames(f, w, 120);

    /* 水不應超出世界邊界（x = 64 是第一個未生成 chunk 的邊界） */
    /* FLUID_MAX_BLOCK = (4+1)*16 - 1 = 79，所以 64..79 是允許的 */
    /* 但 80 以上不應該有水（真正的邊界外檢查） */
    CHECK(BlockWorld_Get(w, bx + 1, 10, 0) == BLOCK_WATER, "spreads within bounds");
    CHECK(BlockWorld_Get(w, 80, 10, 0) == BLOCK_AIR, "no water beyond FLUID_MAX_BLOCK");
    CHECK(BlockWorld_Get(w, -65, 10, 0) == BLOCK_AIR, "no water beyond FLUID_MIN_BLOCK");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 6：NULL 參數與越界座標不導致崩潰 */
static void TestNullSafety(void)
{
    printf("TestNullSafety...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* NULL 指標不崩潰、無副作用 */
    Fluid_Notify(NULL, w, 0, 10, 0);
    Fluid_Notify(f, NULL, 0, 10, 0);
    Fluid_Update(NULL, w, NULL);
    Fluid_Update(f, NULL, NULL);

    /* y 超出 chunk 高度不崩潰（水源放 y = MC_CHUNK_HEIGHT 上方） */
    Fluid_Notify(f, w, 0, MC_CHUNK_HEIGHT, 0);
    Fluid_Notify(f, w, 0, -1, 0);

    /* 無任何水的工作清單：Update 應安全返回 */
    Fluid_Update(f, w, NULL);

    CHECK(1, "NULL/out-of-range inputs survived");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 7：岩漿水平擴散與向下流動 */
static void TestLavaFlow(void)
{
    printf("TestLavaFlow...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    /* 地板防止向下流；岩漿源頭在 (0,10,0) */
    for (int x = -6; x <= 6; x++)
        for (int z = -6; z <= 6; z++)
            BlockWorld_Set(w, x, 9, z, BLOCK_STONE);
    BlockWorld_Set(w, 0, 10, 0, BLOCK_LAVA);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 150);

    /* 源頭保持；水平擴散距離 3（水位 4→3→2→1），比水（7）短 */
    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_LAVA, "lava source remains");
    CHECK(BlockWorld_Get(w, 1, 10, 0) == BLOCK_LAVA, "lava spreads +x");
    CHECK(BlockWorld_Get(w, 2, 10, 0) == BLOCK_LAVA, "lava spreads 2 cells");
    CHECK(BlockWorld_Get(w, 3, 10, 0) == BLOCK_LAVA, "lava reaches distance 3");
    CHECK(BlockWorld_Get(w, 4, 10, 0) == BLOCK_AIR, "lava stops at distance 4");
    CHECK(BlockWorld_Get(w, -3, 10, 0) == BLOCK_LAVA, "lava spreads -x");
    CHECK(BlockWorld_Get(w, 0, 10, 3) == BLOCK_LAVA, "lava spreads +z");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);

    /* 岩漿向下流動：無地板時逐格落下 */
    w = BlockWorld_Create();
    f = Fluid_Create();
    BlockWorld_Set(w, 0, 10, 0, BLOCK_LAVA);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 120);

    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_LAVA, "lava source remains (falling)");
    CHECK(BlockWorld_Get(w, 0, 6, 0) == BLOCK_LAVA, "lava falls through air");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 8：水＋岩漿反應（黑曜石／圓石；水保留） */
static void TestWaterLavaReaction(void)
{
    printf("TestWaterLavaReaction...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    for (int x = -6; x <= 6; x++)
        for (int z = -6; z <= 6; z++)
            BlockWorld_Set(w, x, 9, z, BLOCK_STONE);

    /* (a) 源頭岩漿（水位 4）相鄰水 → 黑曜石；水保留 */
    BlockWorld_Set(w, 1, 10, 0, BLOCK_WATER);
    BlockWorld_Set(w, 0, 10, 0, BLOCK_LAVA);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 60);

    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_OBSIDIAN,
          "lava source + water -> obsidian");
    CHECK(BlockWorld_Get(w, 1, 10, 0) == BLOCK_WATER,
          "water survives reaction (source case)");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);

    /* (b) 流動岩漿（水位 < 4）相鄰水 → 圓石；水保留 */
    w = BlockWorld_Create();
    f = Fluid_Create();
    for (int x = -6; x <= 6; x++)
        for (int z = -6; z <= 6; z++)
            BlockWorld_Set(w, x, 9, z, BLOCK_STONE);

    /* 水放在距離 2（流動岩漿先擴散到距離 1 才碰到水） */
    BlockWorld_Set(w, 2, 10, 0, BLOCK_WATER);
    BlockWorld_Set(w, 0, 10, 0, BLOCK_LAVA);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 60);

    CHECK(BlockWorld_Get(w, 1, 10, 0) == BLOCK_COBBLESTONE,
          "flowing lava + water -> cobblestone");
    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_LAVA,
          "lava source unaffected (no water adjacent)");
    CHECK(BlockWorld_Get(w, 2, 10, 0) == BLOCK_WATER,
          "water survives reaction (flowing case)");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

/* 測試 9：點燃（木頭相鄰岩漿燒毀；石頭不受影響） */
static void TestLavaIgnites(void)
{
    printf("TestLavaIgnites...\n");
    BlockWorld *w = BlockWorld_Create();
    Fluid *f = Fluid_Create();

    for (int x = -6; x <= 6; x++)
        for (int z = -6; z <= 6; z++)
            BlockWorld_Set(w, x, 9, z, BLOCK_STONE);

    /* 木頭放在岩漿「上方」：燒掉後岩漿不會向上流，最終狀態可預測 */
    BlockWorld_Set(w, 0, 11, 0, BLOCK_WOOD);   /* 可燃 */
    BlockWorld_Set(w, -1, 10, 0, BLOCK_STONE); /* 不可燃 */
    BlockWorld_Set(w, 0, 10, 0, BLOCK_LAVA);
    Fluid_Notify(f, w, 0, 10, 0);
    RunFrames(f, w, 200);   /* BURN_TICKS=90 + 傳播／冷卻緩衝 */

    CHECK(BlockWorld_Get(w, 0, 11, 0) == BLOCK_AIR,
          "wood above lava burns away");
    CHECK(BlockWorld_Get(w, -1, 10, 0) == BLOCK_STONE,
          "stone unaffected by lava");
    CHECK(BlockWorld_Get(w, 0, 10, 0) == BLOCK_LAVA,
          "lava itself unaffected");

    Fluid_Destroy(f);
    BlockWorld_Destroy(w);
}

int main(void)
{
    printf("=== Fluid Simulation Tests ===\n\n");

    TestFlowDown();
    TestHorizontalSpread();
    TestRecede();
    TestNoInfiniteFlood();
    TestWorldBounds();
    TestNullSafety();
    TestLavaFlow();
    TestWaterLavaReaction();
    TestLavaIgnites();

    printf("\n=== Results: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}