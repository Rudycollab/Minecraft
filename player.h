/*
 * player.h - 玩家控制介面（feat/player）
 *
 * 職責：
 *   - 封裝玩家視角（yaw/pitch）、物理剛體（feat/physics）與頭部搖晃
 *   - 讀取鍵鼠輸入：WASD 行走、Shift 疾跑、Space 跳躍、滑鼠視角、Alt 暫停視角
 *   - 提供攝影機位置／方向給渲染與選取（射線投射）使用
 *
 * 依賴方向：core -> player -> physics -> blocks。
 */
#ifndef PLAYER_H
#define PLAYER_H

#include "Minecraft.h"
#include "blocks.h"
#include "physics.h"
#include "raylib.h"

/* ============================================================
 * 玩家
 * ============================================================ */

typedef struct Player {
    PhysicsBody body;   /* 物理剛體（腳底中心基準） */
    float       yaw;    /* 視角水平角（度） */
    float       pitch;  /* 視角俯仰角（度，+上 -下） */
    float       bobPhase;  /* 頭部搖晃相位累加器 */
    float       bobAmp;    /* 頭部搖晃振幅（0~1，靜止時衰減到 0） */
} Player;

/* ============================================================
 * 公開介面
 * ============================================================ */

/* 初始化玩家：剛體置於 (x, y, z)（y 為腳底高度），視角 yaw/pitch（度） */
void Player_Init(Player *p, float x, float y, float z, float yaw, float pitch);

/*
 * 推進玩家一幀：讀取輸入 -> 物理 -> 頭部搖晃。
 * 內部消費 GetMouseDelta()，每幀只應呼叫一次。
 */
void Player_Update(Player *p, const BlockWorld *world, float dt);

/* 視角方向單位向量（yaw/pitch -> 向量） */
Vector3 Player_Dir(const Player *p);

/* 攝影機位置：眼睛位置＋頭部搖晃偏移（只影響視聽，不動物理剛體） */
Vector3 Player_CamPos(const Player *p);

#endif /* PLAYER_H */
