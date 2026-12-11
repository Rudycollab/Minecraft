/*
 * physics.h - 玩家物理介面（feat/physics）
 *
 * 職責：
 *   - PhysicsBody：腳底中心為基準的軸對齊BoundingBox（AABB）剛體
 *   - 重力、跳躍、水平行走（加速／摩擦）
 *   - 逐軸 AABB 碰撞解析（Y 先、X/Z 後），y<0 視為 solid 防止掉落世界
 *
 * 依賴方向：core -> physics -> blocks。
 * feat/player 之後接手：更精細的移動手感、潛行／疾跑、水下物理等。
 */
#ifndef PHYSICS_H
#define PHYSICS_H

#include "Minecraft.h"
#include "blocks.h"
#include "raylib.h"

/* ============================================================
 * 物理剛體
 * ============================================================ */

/* pos 為「腳底中心」；AABB 水平半徑 halfWidth、垂直高度 height */
typedef struct PhysicsBody {
    Vector3 pos;        /* 腳底中心（世界座標） */
    Vector3 vel;        /* 速度（格／秒） */
    float   halfWidth;  /* 水平半徑（MC_PLAYER_WIDTH / 2） */
    float   height;     /* 高度（MC_PLAYER_HEIGHT） */
    bool    grounded;   /* 本幀是否站立於 solid 方塊上 */
} PhysicsBody;

/* ============================================================
 * 公開介面
 * ============================================================ */

/* 初始化剛體：置於 (x, y, z)（y 為腳底高度） */
void Physics_Init(PhysicsBody *body, float x, float y, float z);

/*
 * 推進物理一個時間步：
 *   wish     - 水平期望移動方向（y 分量忽略；長度 > 1 時正規化）
 *   wantJump - 本幀是否按下跳躍（僅 grounded 時生效）
 *   speed    - 水平目標速度（格／秒；行走／疾跑由呼叫端決定）
 * dt 上限截為 1/20 秒，內部再子步進防止高速穿透。
 */
void Physics_Update(PhysicsBody *body, const BlockWorld *world,
                    float dt, Vector3 wish, bool wantJump, float speed);

/* 眼睛（攝影機）位置：頭頂下方 PHYSICS_EYE_OFFSET 處 */
Vector3 Physics_EyePos(const PhysicsBody *body);

#endif /* PHYSICS_H */