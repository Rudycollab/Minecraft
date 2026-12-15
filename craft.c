/*
 * craft.c - 合成／燒煉邏輯（feat/craft）
 *
 * 配方以靜態資料表呈現；合成與燒煉皆為立即式：
 *   - 素材（＋燃料）足夠 → 一次消耗、一次產出
 *   - 素材不足 → 不消耗任何東西，回傳 false
 *
 * 燃料：熔爐每次燒煉消耗 1 煤炭（BLOCK_COAL）。
 */
#include "craft.h"
#include <string.h>

/* ============================================================
 * 工作檯合成配方表
 * ============================================================ */
typedef struct CraftRecipe {
    CraftInput inputs[CRAFT_MAX_INPUTS];
    int        inputCount;
    BlockID    outId;
    int        outCount;
} CraftRecipe;

static const CraftRecipe kCraftRecipes[] = {
    /* 1 木棒：1 木頭 -> 4 木棒 */
    { { {BLOCK_WOOD, 1} }, 1, BLOCK_STICK, 4 },
    /* 2 工作檯：4 木頭 -> 1 工作檯 */
    { { {BLOCK_WOOD, 4} }, 1, BLOCK_CRAFTING_TABLE, 1 },
    /* 3 火把：1 煤炭 + 1 木棒 -> 4 火把 */
    { { {BLOCK_COAL, 1}, {BLOCK_STICK, 1} }, 2, BLOCK_TORCH, 4 },
    /* 4 熔爐：8 石頭 -> 1 熔爐 */
    { { {BLOCK_STONE, 8} }, 1, BLOCK_FURNACE, 1 },
    /* 5 木鎬：3 木頭 + 2 木棒 */
    { { {BLOCK_WOOD, 3}, {BLOCK_STICK, 2} }, 2, BLOCK_WOODEN_PICKAXE, 1 },
    /* 6 木鏟：1 木頭 + 2 木棒 */
    { { {BLOCK_WOOD, 1}, {BLOCK_STICK, 2} }, 2, BLOCK_WOODEN_SHOVEL, 1 },
    /* 7 石鎬：3 石頭 + 2 木棒 */
    { { {BLOCK_STONE, 3}, {BLOCK_STICK, 2} }, 2, BLOCK_STONE_PICKAXE, 1 },
    /* 8 石鏟：1 石頭 + 2 木棒 */
    { { {BLOCK_STONE, 1}, {BLOCK_STICK, 2} }, 2, BLOCK_STONE_SHOVEL, 1 },
    /* 9 鐵鎬：3 鐵錠 + 2 木棒 */
    { { {BLOCK_IRON_INGOT, 3}, {BLOCK_STICK, 2} }, 2, BLOCK_IRON_PICKAXE, 1 },
    /* 10 鐵鏟：1 鐵錠 + 2 木棒 */
    { { {BLOCK_IRON_INGOT, 1}, {BLOCK_STICK, 2} }, 2, BLOCK_IRON_SHOVEL, 1 },
};

#define CRAFT_RECIPE_COUNT ((int)(sizeof(kCraftRecipes) / sizeof(kCraftRecipes[0])))

int Craft_RecipeCount(void)
{
    return CRAFT_RECIPE_COUNT;
}

int Craft_GetRecipe(int i, CraftInput *inputs, int maxInputs,
                    BlockID *outId, int *outCount)
{
    if (i < 0 || i >= CRAFT_RECIPE_COUNT) return 0;
    const CraftRecipe *r = &kCraftRecipes[i];
    int n = r->inputCount < maxInputs ? r->inputCount : maxInputs;
    for (int k = 0; k < n; k++) inputs[k] = r->inputs[k];
    if (outId)    *outId    = r->outId;
    if (outCount) *outCount = r->outCount;
    return r->inputCount;
}

bool Craft_TryCraft(Backpack *bp, int recipeIndex)
{
    if (recipeIndex < 0 || recipeIndex >= CRAFT_RECIPE_COUNT) return false;
    const CraftRecipe *r = &kCraftRecipes[recipeIndex];

    /* 先確認所有素材足夠（不足則完全不消耗） */
    for (int k = 0; k < r->inputCount; k++) {
        if (Backpack_Count(bp, r->inputs[k].id) < r->inputs[k].count) return false;
    }
    /* 消耗素材 */
    for (int k = 0; k < r->inputCount; k++) {
        Backpack_Remove(bp, r->inputs[k].id, r->inputs[k].count);
    }
    /* 加入產物 */
    Backpack_AddMany(bp, r->outId, r->outCount);
    return true;
}

/* ============================================================
 * 熔爐燒煉配方表（每項消耗 1 煤炭燃料）
 * ============================================================ */
typedef struct SmeltRecipe {
    BlockID inId;
    int     inCount;
    BlockID outId;
    int     outCount;
} SmeltRecipe;

static const SmeltRecipe kSmeltRecipes[] = {
    { BLOCK_BEEF,      1, BLOCK_COOKED_BEEF, 1 },  /* 烤牛肉 */
    { BLOCK_PORK,      1, BLOCK_COOKED_PORK, 1 },  /* 烤豬肉 */
    { BLOCK_IRON_ORE,  1, BLOCK_IRON_INGOT,  1 },  /* 煉鐵 */
    { BLOCK_GOLD_ORE,  1, BLOCK_GOLD_INGOT,  1 },  /* 煉金 */
};

#define SMELT_RECIPE_COUNT ((int)(sizeof(kSmeltRecipes) / sizeof(kSmeltRecipes[0])))

int Smelt_RecipeCount(void)
{
    return SMELT_RECIPE_COUNT;
}

bool Smelt_GetRecipe(int i, BlockID *inId, int *inCount,
                     BlockID *outId, int *outCount)
{
    if (i < 0 || i >= SMELT_RECIPE_COUNT) return false;
    const SmeltRecipe *r = &kSmeltRecipes[i];
    if (inId)    *inId    = r->inId;
    if (inCount) *inCount = r->inCount;
    if (outId)    *outId    = r->outId;
    if (outCount) *outCount = r->outCount;
    return true;
}

bool Smelt_TrySmelt(Backpack *bp, int recipeIndex)
{
    if (recipeIndex < 0 || recipeIndex >= SMELT_RECIPE_COUNT) return false;

    /* 燃料不足則不燒煉 */
    if (Backpack_Count(bp, BLOCK_COAL) < 1) return false;

    const SmeltRecipe *r = &kSmeltRecipes[recipeIndex];
    if (Backpack_Count(bp, r->inId) < r->inCount) return false;

    Backpack_Remove(bp, r->inId, r->inCount);
    Backpack_Remove(bp, BLOCK_COAL, 1);
    Backpack_AddMany(bp, r->outId, r->outCount);
    return true;
}
