/*
 * core.h - 核心引擎介面（feat/core）
 *
 * 核心引擎負責：視窗初始化、主迴圈、遊戲狀態機。
 * 後續子系統（blocks、world-gen、rendering、player、physics）
 * 將由各自的分支掛進 core.c 的主迴圈中。
 */
#ifndef CORE_H
#define CORE_H

/*
 * Core_Run: 初始化視窗並進入主迴圈（更新 -> 繪製），
 * 直到視窗關閉或遊戲進入 STATE_QUIT 為止，回傳前完成清理。
 */
void Core_Run(void);

#endif /* CORE_H */