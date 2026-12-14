/*
 * test_inv.c - 物品欄（收集制）單元測試
 *
 * 驗證：
 *   1. 初始狀態為空（不再預填全部方塊）
 *   2. 收集：同類堆疊、異類放下一格、無效 ID 忽略
 *   3. 堆疊上限 INV_STACK_MAX
 *   4. 放置消耗：數量遞減、歸零時格子清空
 *   5. 存檔回合（v2）：數量與選取格完整還原
 *   6. v1 舊存檔移轉：非空格數量視為 1
 */
#include "blocks.h"
#include "save.h"
#include "worldgen.h"
#include "player.h"
#include <stdio.h>
#include <string.h>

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

/* 測試 5：存檔回合（v2） */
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

    bool ok = Save_Game("test_inv.sav", w, &p, &inv);
    CHECK(ok, "save succeeds");

    /* 載入至新世界＋新物品欄 */
    BlockWorld *w2 = BlockWorld_Create();
    WorldGen_Generate(w2, 0, 0, 0, 0);
    Player p2;
    Inventory inv2;
    Inv_Init(&inv2);
    ok = Load_Game("test_inv.sav", w2, &p2, &inv2);
    CHECK(ok, "load succeeds");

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
    bool ok = Load_Game("test_inv_v1.sav", w, &p, &inv);
    CHECK(ok, "v1 save loads");
    CHECK(inv.slots[0] == BLOCK_STONE && inv.counts[0] == 1,
          "v1 stone migrated with count 1");
    CHECK(inv.slots[1] == BLOCK_DIRT && inv.counts[1] == 1,
          "v1 dirt migrated with count 1");
    CHECK(inv.slots[2] == BLOCK_AIR && inv.counts[2] == 0,
          "v1 empty slot stays empty");

    BlockWorld_Destroy(w);
    remove("test_inv_v1.sav");
}

int main(void)
{
    TestInitEmpty();
    TestAddStack();
    TestStackCap();
    TestConsume();
    TestSaveLoad();
    TestV1Migration();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}