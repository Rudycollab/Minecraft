/*
 * save.h - 存檔／讀檔介面（feat/save-load）
 *
 * 職責：
 *   - 將玩家狀態（位置、視角）、物品欄、方塊差異存至二進位檔案
 *   - 從檔案還原：先由 worldgen 重建地形，再套(player)方塊差異
 *   - 方塊差異偵測：重生成參考世界，逐格比對，只記錄不同的格子
 *
 * 依賴方向：core -> save -> {blocks, worldgen, player}。
 */
#ifndef SAVE_H
#define SAVE_H

#include "Minecraft.h"
#include "blocks.h"
#include "player.h"

/* 預設存檔檔名 */
#define SAVE_FILE "world.sav"

/* 存檔格式magic："MCSV" */
#define SAVE_MAGIC 0x4D435356u
/* 存檔格式版本：
 * v1：物品欄僅方塊 ID（預填全部方塊的舊格式）
 * v2：物品欄＋每格數量（收集制；載入 v1 時自動移轉，
 *     非空格數量視為 1） */
#define SAVE_VERSION 2u

/*
 * 儲存遊戲狀態至 path。
 * 回傳 true 成功；false 失敗（參數無效、檔案無法寫入等）。
 */
bool Save_Game(const char *path,
               const BlockWorld *world,
               const Player *player,
               const Inventory *inv);

/*
 * 從 path 載入遊戲狀態。
 * 呼叫端須先建立世界並生成地形（WorldGen_Generate），
 * 本函數在其上套(player)方塊差異、還原玩家與物品欄。
 * 回傳 true 成功；false 檔案不存在或格式錯誤（呼叫端保持原始狀態）。
 */
bool Load_Game(const char *path,
               BlockWorld *world,
               Player *player,
               Inventory *inv);

#endif /* SAVE_H */