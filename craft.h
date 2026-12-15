/*
 * craft.h - 合成／燒煉介面（feat/craft）
 *
 * 本檔案負責：
 *   - 工作檯合成配方資料（木棒、火把、工作檯、熔爐、各階工具）
 *   - 熔爐燒煉配方資料（烤肉、煉鐵／金）
 *   - 立即式合成／燒煉：素材足夠即消耗並產出，無進度條狀態
 *
 * 依賴方向：core -> craft -> blocks（Backpack API）。
 * 配方以資料表呈現，gui.c 據此繪製圖示化選單。
 */
#ifndef CRAFT_H
#define CRAFT_H

#include "blocks.h"

/* ============================================================
 * 工作檯合成
 * ============================================================ */

/* 合成素材項目 */
typedef struct CraftInput {
    BlockID id;
    int     count;
} CraftInput;

#define CRAFT_MAX_INPUTS 4

/* 配方總數 */
int Craft_RecipeCount(void);

/* 取得配方 i 的內容；回傳素材種數（0＝索引無效）。
 * inputs 填入素材陣列（最多 maxInputs 項），outId/outCount 填入產物。 */
int Craft_GetRecipe(int i, CraftInput *inputs, int maxInputs,
                    BlockID *outId, int *outCount);

/* 嘗試合成配方 i：素材足夠則全部消耗並加入產物，回傳 true；
 * 素材不足或索引無效回傳 false（不消耗任何東西）。 */
bool Craft_TryCraft(Backpack *bp, int recipeIndex);

/* ============================================================
 * 熔爐燒煉
 * ============================================================ */

/* 燒煉配方總數 */
int Smelt_RecipeCount(void);

/* 取得燒煉配方 i；回傳 true＝索引有效。
 * inId/inCount 為輸入，outId/outCount 為產物。 */
bool Smelt_GetRecipe(int i, BlockID *inId, int *inCount,
                     BlockID *outId, int *outCount);

/* 嘗試燒煉配方 i：輸入足夠且煤炭燃料足夠時，消耗輸入與 1 煤炭、
 * 加入產物，回傳 true；否則 false（不消耗任何東西）。 */
bool Smelt_TrySmelt(Backpack *bp, int recipeIndex);

#endif /* CRAFT_H */
