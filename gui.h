/*
 * gui.h - 圖形介面（feat/gui）
 *
 * 職責：
 *   - UI 字型載入（external/fonts/ui.ttf，Noto Sans TC 子集）
 *   - HUD：快捷列＋狀態列＋十字準星（自 core.c 移入）
 *   - 主選單（STATE_MENU）：開始遊戲／結束遊戲＋操作說明
 *   - 暫停選單（STATE_PAUSED）：繼續／存檔並離開／不存檔離開
 *   - 背包畫面（STATE_BACKPACK）：方塊種類清單＋快捷列指派
 *
 * 依賴方向：core -> gui -> blocks/player（只讀資料，不觸碰遊戲邏輯）。
 */
#ifndef GUI_H
#define GUI_H

#include "Minecraft.h"
#include "blocks.h"
#include "player.h"
#include "raylib.h"

/* ============================================================
 * 字型
 * ============================================================ */

/* 載入 UI 字型；失敗時退回 raylib 預設字型（主控台警告） */
void Gui_LoadFont(const char *path);
void Gui_UnloadFont(void);

/* ============================================================
 * HUD（遊玩時繪製）
 * ============================================================ */

typedef struct GuiHudData {
    const Inventory *inv;    /* 快捷列物品欄（指派種類） */
    const Backpack  *bp;     /* 背包（快捷列顯示各指派種類的數量） */
    const Player    *player; /* 玩家（狀態列顯示座標） */
    int fps;
    float mineProgress;     /* 破壞進度 0..1；<0 表示未在破壞 */
    OffHandTool tool;       /* 副手拿道具（HUD 圖示顯示） */
} GuiHudData;

void Gui_DrawHud(const GuiHudData *data);

/* 死亡畫面（feat/health）：半透明紅覆蓋＋「YOU DIED」＋RESPAWN 按鈕；
 * 回傳 true 表示玩家點擊重生 */
bool Gui_DrawDeathScreen(void);

/* ============================================================
 * 選單
 * ============================================================ */

typedef enum GuiMenuResult {
    GUI_MENU_NONE = 0,   /* 本幀無操作 */
    GUI_MENU_CONTINUE,   /* 繼續（回到遊戲） */
    GUI_MENU_SAVE_QUIT,  /* 存檔並離開 */
    GUI_MENU_QUIT,       /* 結束（不存檔／主選單結束） */
} GuiMenuResult;

/* 主選單覆蓋層（背景已繪製世界場景）；回傳玩家選擇 */
GuiMenuResult Gui_DrawMainMenu(void);

/* 暫停選單覆蓋層（背景已繪製世界場景＋HUD）；回傳玩家選擇 */
GuiMenuResult Gui_DrawPauseMenu(void);

/* ============================================================
 * 背包畫面（STATE_BACKPACK）
 * ============================================================ */

/*
 * 背包畫面覆蓋層（背景已繪製世界場景＋HUD）。
 * 操作：點擊背包中的方塊種類 → 拿起（高亮顯示）；
 *       再點擊下方快捷列任一格 → 指派該格並清除拿起。
 * bpHeld 為目前拿起中的方塊 ID（-1＝未拿起），函數會就地更新。
 * 關閉按鍵（B／ESC）由 core.c 處理，本函數只負責繪製與指派。
 */
void Gui_DrawBackpack(const Backpack *bp, Inventory *inv, int *bpHeld);

/* ============================================================
 * 工作站介面（合成檯／熔爐）
 * ============================================================ */

/* 合成檯介面覆蓋層（背景已繪製世界場景＋HUD）；
 * 回傳被點擊的配方列索引（-1 無），供 core.c 執行合成 */
int Gui_DrawCrafting(const Backpack *bp);

/* 熔爐介面覆蓋層（背景已繪製世界場景＋HUD）；
 * 回傳被點擊的燒煉列索引（-1 無），供 core.c 執行燒煉 */
int Gui_DrawFurnace(const Backpack *bp);

#endif /* GUI_H */