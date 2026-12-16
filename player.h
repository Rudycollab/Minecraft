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
    float       speedTimer;  /* 吃肉跑速加成剩餘時間（秒，0＝無加成；不存檔） */
    /* ---- 生命（feat/health） ---- */
    float       health;    /* 目前生命（<=0 死亡；上限 MC_PLAYER_MAX_HEALTH） */
    float       air;       /* 氧氣（水下消耗，0 時溺水；上限 MC_PLAYER_MAX_AIR） */
    float       regenTimer; /* 受傷後回復倒數（>0 時不回復；不存檔） */
    float       hurtTimer;  /* 受傷抖動特效剩餘時間（>0 時攝影機抖動；不存檔） */
    float       hurtSoundCd; /* 受傷音效間隔倒數（持續受傷時週期性發聲；不存檔） */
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

/*
 * 吃肉：目前選取格為牛肉／豬肉且背包數量 > 0 時，由背包消耗一個
 * 並獲得跑速加成（MC_EAT_BOOST_TIME 秒、倍率 MC_EAT_BOOST_MULT；
 * 重吃重新計時）。成功回傳 true；非肉類、數量不足或參數為 NULL
 * 時不消耗、回傳 false。
 */
bool Player_EatMeat(Player *p, const Inventory *inv, Backpack *bp);

/* 視角方向單位向量（yaw/pitch -> 向量） */
Vector3 Player_Dir(const Player *p);

/* 攝影機位置：眼睛位置＋頭部搖晃偏移（只影響視聽，不動物理剛體） */
Vector3 Player_CamPos(const Player *p);

#endif /* PLAYER_H */
