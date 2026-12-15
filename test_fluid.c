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

int main(void)
{
    printf("=== Fluid Simulation Tests ===\n\n");

    TestFlowDown();
    TestHorizontalSpread();
    TestRecede();
    TestNoInfiniteFlood();
    TestWorldBounds();
    TestNullSafety();

    printf("\n=== Results: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}