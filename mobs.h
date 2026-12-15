/*
 * mobs.h - 動物模組（feat/mobs）
 *
 * 職責：
 *   - 動物生成：世界生成後於地表隨機生成牛／羊／豬／雞；
 *     數量低於 MOBS_RESPAWN_MIN 時定時於玩家附近補充生成（防滅絕）
 *   - 繁殖：同種動物彼此接近且總數未達上限時，機率和附近生子
 *   - 漫遊 AI：定時隨機換向行走，Physics_Update 復用玩家物理
 *   - 環境叫聲：不定時播放所屬動物叫聲（僅玩家附近 audible）
 *   - 互動：右鍵餵食（叫聲＋愛心粒子）；射線選取供 core 判斷目標
 *   - 戰鬥：受擊扣血（紅閃反饋）、死亡移除並掉落物品入物品欄
 *
 * 依賴方向：core -> mobs -> physics/audio/blocks。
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
#define MOBS_RESPAWN_MIN     8   /* 數量低於此值時啟動定時補充生成（防滅絕） */
#define MOBS_RESPAWN_INTERVAL 8.0f  /* 補充生成嘗試間隔（秒） */
#define MOBS_RESPAWN_MIN_DIST 10.0f /* 補充生成點與玩家最小距離（格），避免憑空出現 */
#define MOBS_BREED_INTERVAL 6.0f   /* 繁殖檢查間隔（秒） */
#define MOBS_BREED_DIST     3.5f   /* 繁殖的同種配對距離上限（格） */
#define MOBS_BREED_CHANCE   0.25f  /* 每輪每對配對的繁殖成功率 */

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
    float       health;      /* 目前生命（<=0 時死亡移除） */
    float       hurtTimer;   /* 受擊紅閃剩餘秒數（>0 顯示） */
} Mob;

typedef struct MobSystem {
    Mob mobs[MOBS_MAX];
    int count;
    float respawnTimer;  /* 距離下次補充生成嘗試的秒數（不存檔） */
    float breedTimer;    /* 距離下次繁殖檢查的秒數（不存檔） */
} MobSystem;

/* ============================================================
 * 公開介面
 * ============================================================ */

/* 初始化並生成動物：於世界內隨機地表位置生成（水／懸空處跳過） */
void Mobs_Init(MobSystem *sys, const BlockWorld *world);

/* 依動物型別還原物理尺寸（halfWidth／height）；
 * 存檔載入後呼叫（Physics_Init 只設位置，尺寸須另行補上） */
void Mobs_ApplyTraits(Mob *m);

/*
 * 推進所有動物一幀：漫遊 AI＋物理＋叫聲計時。
 * playerPos 用於叫聲音量衰減（距離遠則不播放），
 * 並作為補充生成的中心（數量低於 MOBS_RESPAWN_MIN 時計時生成）。
 * 另定時檢查繁殖：同種動物接近且總數未達 MOBS_MAX 時機率生子。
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

/*
 * 傷害指定動物：扣血＋紅閃＋叫聲；生命歸零時死亡。
 * 死亡時將該動物自系統移除（與最後一隻交換，呼叫端索引因此失效，
 * 須重新射線選取）並把掉落物收入物品欄（inv 可為 NULL＝丟棄）。
 */
void Mobs_Damage(MobSystem *sys, int index, float dmg, Inventory *inv);

/* 直接終結指定動物（與傷害致死相同流程：移除＋掉落） */
void Mobs_Kill(MobSystem *sys, int index, Inventory *inv);

/* 取得指定動物生命比例 0..1（HUD 血條用）；索引無效回 0 */
float Mobs_HealthFrac(const MobSystem *sys, int index);

/* 箭矢命中動物：等同近戰傷害（可能致死並掉落） */
void Mobs_HitByArrow(MobSystem *sys, int index, float dmg, Inventory *inv);

#endif /* MOBS_H */