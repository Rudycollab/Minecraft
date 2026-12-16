/*
 * audio.h - 音效介面（feat/audio）
 *
 * 職責：
 *   - 音訊裝置初始化／清理（InitAudioDevice／CloseAudioDevice）
 *   - 程式化合成短音效（記憶體中組出 WAV 位元組，
 *     無需外部音效素材檔），經 LoadWaveFromMemory 載入為 Sound
 *   - 提供方塊破壞／放置、腳步、跳躍、落地、UI 點擊等播放介面
 *   - 每次播放附輕微隨機音高變化，避免重複感
 *   - 音訊裝置不可用時（如無音效環境）所有播放介面為 no-op，
 *     遊戲本體不受影響
 *
 * 依賴方向：core -> audio -> blocks（唯讀，方塊音色變化用）。
 */
#ifndef AUDIO_H
#define AUDIO_H

#include "blocks.h"

/* ============================================================
 * 生命週期
 * ============================================================ */

/* 初始化音訊裝置並合成、載入全部音效；
 * 失敗（無音訊裝置）時僅記錄警告，之後播放皆為 no-op */
void Audio_Init(void);

/* 卸載音效並關閉音訊裝置 */
void Audio_Shutdown(void);

/* ============================================================
 * 音量
 * ============================================================ */

/* 設定主音量（0.0~1.0，超出範圍自動鉗制） */
void Audio_SetMasterVolume(float volume);

/* ============================================================
 * 動物叫聲（feat/mobs 使用；型別定義於此避免 mobs <-> audio 互相依賴）
 * ============================================================ */

typedef enum AnimalSound {
    ANIMAL_COW,
    ANIMAL_SHEEP,
    ANIMAL_PIG,
    ANIMAL_CHICKEN,
    ANIMAL_COUNT
} AnimalSound;

/* 播放指定動物叫聲（音高隨機變化由內部處理） */
void Audio_PlayAnimal(AnimalSound type);

/* ============================================================
 * 音效事件
 * ============================================================ */

/* 方塊破壞／放置：依方塊類型調整音高與音量 */
void Audio_PlayBreak(BlockID id);
void Audio_PlayPlace(BlockID id);

/* 腳步（站立且水平移動時由 core 依節奏呼叫） */
void Audio_PlayFootstep(void);

/* 跳躍／落地（impactSpeed 為落地瞬間的下墜速度，格／秒） */
void Audio_PlayJump(void);
void Audio_PlayLand(float impactSpeed);

/* UI 點擊（選單按鈕） */
void Audio_PlayUiClick(void);

/* 吃肉（右鍵消耗牛肉／豬肉） */
void Audio_PlayEat(void);

/* 受傷（溺水／岩漿持續受傷時週期性播放的疼痛悶哼） */
void Audio_PlayHurt(void);

#endif /* AUDIO_H */