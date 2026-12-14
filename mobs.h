/*
 * mobs.h - 動物模組（feat/mobs）
 *
 * 職責：
 *   - 動物生成：世界生成後於地表隨機生成牛／羊／豬／雞
 *   - 漫遊 AI：定時隨機換向行走，Physics_Update 復用玩家物理
 *   - 環境叫聲：不定時播放所屬動物叫聲（僅玩家附近 audible）
 *   - 互動：右鍵餵食（叫聲＋愛心粒子）；射線選取供 core 判斷目標
 *
 * 依賴方向：core -> mobs -> physics/audio/blocks。
 * 動物不存檔：每次啟動重新生成（與存檔系統解耦）。
 */
#ifndef MOBS_H
#define MOBS_H

#include "Minecraft.h"
#include "blocks.h"
#include "physics.h"
#include "audio.h"
#include "raylib.h"

/* ============================================================
 * 動物定義
 * ============================================================ */

#define MOBS_MAX 24          /* 同時存在的動物上限 */
#define MOBS_AUDIBLE_DIST 24.0f  /* 叫聲 audible 距離（格） */

typedef enum MobType {
    MOB_COW,
    MOB_SHEEP,
    MOB_PIG,
    MOB_CHICKEN,
    MOB_TYPE_COUNT
} MobType;

typedef struct Mob {
    MobType     type;
    PhysicsBody body;        /* 腳底中心基準（feat/physics 復用） */
    float       yaw;         /* 面朝方向（度，0=+Z） */
    float       wanderTimer; /* 距離下次換向／停止的秒數 */
    float       soundTimer;  /* 距離下次叫聲的秒數 */
    float       heartTimer;  /* 餵食愛心粒子剩餘秒數（>0 顯示） */
    float       walkPhase;   /* 腿部 walking 動畫相位（行走時推進） */
    bool        walking;     /* 目前是否行走中 */
} Mob;

typedef struct MobSystem {
    Mob mobs[MOBS_MAX];
    int count;
} MobSystem;

/* ============================================================
 * 公開介面
 * ============================================================ */

/* 初始化並生成動物：於世界內隨機地表位置生成（水／懸空處跳過） */
void Mobs_Init(MobSystem *sys, const BlockWorld *world);

/*
 * 推進所有動物一幀：漫遊 AI＋物理＋叫聲計時。
 * playerPos 用於叫聲音量衰減（距離遠則不播放）。
 */
void Mobs_Update(MobSystem *sys, const BlockWorld *world,
                 float dt, Vector3 playerPos);

/* 繪製所有動物（BeginMode3D 內呼叫）：身體＋頭部＋愛心粒子 */
void Mobs_Draw(const MobSystem *sys);

/* 射線投射：回傳第一個被擊中的動物索引（AABB 相交）；無則 -1。
 * tOut 非 NULL 時寫入射線到該動物的距離（供與方塊距離比較） */
int Mobs_Raycast(const MobSystem *sys, Vector3 origin, Vector3 dir,
                 float maxDist, float *tOut);

/* 餵食指定動物：播放叫聲並觸發愛心粒子；索引無效時 no-op */
void Mobs_Feed(MobSystem *sys, int index);

#endif /* MOBS_H */