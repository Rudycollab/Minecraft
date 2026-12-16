/*
 * save.h - 存檔／讀檔介面（feat/save-load）
 *
 * 職責：
 *   - 將玩家狀態（位置、視角）、物品欄、動物、方塊差異存至二進位檔案
 *   - 從檔案還原：先由 worldgen 重建地形，再套(player)方塊差異
 *   - 方塊差異偵測：重生成參考世界，逐格比對，只記錄不同的格子
 *
 * 依賴方向：core -> save -> {blocks, worldgen, player, mobs}。
 */
#ifndef SAVE_H
#define SAVE_H

#include "Minecraft.h"
#include "blocks.h"
#include "player.h"
#include "mobs.h"

/* 預設存檔檔名 */
#define SAVE_FILE "world.sav"

/* 存檔格式magic："MCSV" */
#define SAVE_MAGIC 0x4D435356u
/* 存檔格式版本：
 * v1：物品欄僅方塊 ID（預填全部方塊的舊格式）
 * v2：物品欄＋每格數量（收集制；載入 v1 時自動移轉，
 *     非空格數量視為 1）
 * v3：＋動物持久化（型別／位置／面朝／生命／行走狀態；
 *     載入 v1/v2 時無動物資料，呼叫端須自行 Mobs_Init）
 * v4：＋背包計數（以 BlockID 索引的數量陣列）；快捷列僅存
 *     指派種類。載入 v1/v2/v3 時自動移轉：各格數量計入背包
 * v5：背包計數長度隨 BlockID 列舉擴充（v4 發布時列舉僅 14 項，
 *     其後新增 BlockID 而未升版，曾以 v4 之名寫出較長陣列造成
 *     錯位垃圾值）。載入 v4 時自動移轉：逐一嘗試 14／34／目前長度
 *     並以「剩餘區段恰好讀到 EOF」驗證，索引 ≥14 一律歸零
 *     （v4 時期不可能存在合法的新 BlockID 計數）
 * v6：岩漿系統新增 BlockID（圓石 34、黑曜石 35，BLOCK_ID_COUNT
 *     34→36）。載入 v5 時自動移轉：讀 34 筆計數，索引 34–35 歸零 */
#define SAVE_VERSION 6u

/*
 * 儲存遊戲狀態至 path。
 * mobs 可為 NULL（等同空動物系統）。
 * 回傳 true 成功；false 失敗（參數無效、檔案無法寫入等）。
 */
bool Save_Game(const char *path,
               const BlockWorld *world,
               const Player *player,
               const Inventory *inv,
               const Backpack *bp,
               const MobSystem *mobs);

/*
 * 從 path 載入遊戲狀態。
 * 呼叫端須先建立世界並生成地形（WorldGen_Generate），
 * 本函數在其上套(player)方塊差異、還原玩家、物品欄、背包與動物。
 * mobs 可為 NULL（不還原動物）；mobsLoaded 可為 NULL，
 * 非 NULL 時寫入「檔案是否含動物資料」（v3 以上存檔且成功讀取）。
 * 回傳 true 成功；false 檔案不存在或格式錯誤（呼叫端保持原始狀態）。
 */
bool Load_Game(const char *path,
               BlockWorld *world,
               Player *player,
               Inventory *inv,
               Backpack *bp,
               MobSystem *mobs,
               bool *mobsLoaded);

#endif /* SAVE_H */