/*
 * Minecraft.h - 共用工標頭檔
 *
 * 所有子系統（渲染、世界生成、方塊、玩家、物理...）
 * 皆由此檔案取得專案常數、型別定義與版本資訊。
 */
#ifndef MINECRAFT_H
#define MINECRAFT_H

#include <stdbool.h>
#include <stdint.h>

/* ============================================================
 * 專案資訊
 * ============================================================ */
#define MC_NAME        "Minecraft C"
#define MC_VERSION     "0.1.0"
#define MC_VERSION_MAJOR 0
#define MC_VERSION_MINOR 1
#define MC_VERSION_PATCH 0

/* ============================================================
 * 遊戲常數
 * ============================================================ */
/* 視窗 */
#define MC_SCREEN_WIDTH   1280
#define MC_SCREEN_HEIGHT  720
#define MC_TARGET_FPS     60

/* 世界 */
#define MC_CHUNK_SIZE     16    /* chunk 水平邊長（格） */
#define MC_CHUNK_HEIGHT   256   /* chunk 垂直高度（格） */
#define MC_WORLD_RADIUS   4     /* 初始載入 chunk 半徑 */
#define MC_BLOCK_SIZE     1.0f  /* 單一方塊邊長（世界單位） */

/* 物理 */
#define MC_GRAVITY        32.0f   /* 重力加速度（格/秒^2） */
#define MC_JUMP_SPEED     9.0f    /* 跳躍初速（格/秒） */
#define MC_WALK_SPEED     4.3f    /* 行走速度（格/秒） */
#define MC_SPRINT_SPEED   5.6f    /* 疾跑速度（格/秒） */

/* 渲染 */
#define MC_FOG_START      40.0f   /* 迷霧起始距離 */
#define MC_FOG_END        120.0f  /* 迷霧結束距離 */

/* 玩家 */
#define MC_PLAYER_HEIGHT  1.8f
#define MC_PLAYER_WIDTH   0.6f
#define MC_REACH_DIST     5.0f    /* 方塊互動距離 */
#define MC_EAT_BOOST_TIME 12.0f   /* 吃肉後跑速加成持續時間（秒；暫時性、不存檔） */
#define MC_EAT_BOOST_MULT 1.5f    /* 加成期間跑速倍率（疊加於行走／疾跑速度上） */

/* 玩家生命（feat/health）：溺水／岩漿傷害與死亡重生 */
#define MC_PLAYER_MAX_HEALTH 20.0f  /* 生命上限（對應 10 顆心） */
#define MC_PLAYER_MAX_AIR    10.0f  /* 氧氣上限（對應 10 個氣泡） */
#define MC_AIR_DRAIN_RATE    1.0f   /* 頭 submerged 水中氧氣每秒消耗 */
#define MC_AIR_REFILL_RATE   4.0f   /* 離開水後氧氣每秒恢復 */
#define MC_DROWN_DPS         2.0f   /* 氧氣耗盡後溺水每秒傷害 */
#define MC_LAVA_DPS          8.0f   /* 岩漿每秒傷害（快速致死） */
#define MC_REGEN_DELAY       5.0f   /* 受傷後多久開始自動回復（秒） */
#define MC_REGEN_RATE        1.0f   /* 自動回復每秒生命 */

/* 受傷特效（feat/health）：溺水／岩漿持續受傷時的抖動與音效回饋 */
#define MC_HURT_TIME         0.40f  /* 抖動特效持續時間（秒；受傷時重置） */
#define MC_HURT_SHAKE_AMP    0.05f  /* 攝影機抖動幅度（格；隨特效衰減） */
#define MC_HURT_SOUND_GAP    0.70f  /* 持續受傷時音效播放間隔（秒） */

/* 水中／岩漿挖掘（feat/health）：液體中挖掘速度減慢 */
#define MC_MINE_LIQUID_MULT  0.5f   /* 液體中挖掘速度倍率（比平常慢） */

/* ============================================================
 * 基礎型別
 * ============================================================ */
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   i8;
typedef int16_t  i16;
typedef int32_t  i32;
typedef int64_t  i64;

/* 二維/三維向量 */
typedef struct Vec2 {
    float x, y;
} Vec2;

typedef struct Vec3 {
    float x, y, z;
} Vec3;

/* 方塊座標（整數格位） */
typedef struct BlockPos {
    int x, y, z;
} BlockPos;

/* ============================================================
 * 方塊列舉已移至 blocks.h（feat/blocks），需要 BlockID 的
 * 模組請 include "blocks.h"。
 * ============================================================ */

/* ============================================================
 * 遊戲狀態列舉
 * ============================================================ */
typedef enum GameState {
    STATE_MENU,
    STATE_PLAYING,
    STATE_PAUSED,
    STATE_BACKPACK,   /* 背包畫面（世界暫停，可指派快捷列） */
    STATE_CRAFTING,   /* 工作檯合成介面（feat/craft） */
    STATE_FURNACE,    /* 熔爐燒煉介面（feat/craft） */
    STATE_DEAD,       /* 死亡畫面（feat/health）：按「重生」回到出生點 */
    STATE_QUIT,
} GameState;

/* ============================================================
 * 副手拿道具列舉（feat/tools）：依面對目標自動切換
 * ============================================================ */
typedef enum OffHandTool {
    TOOL_NONE,     /* 空手（無目標） */
    TOOL_PICKAXE,  /* 鎬： solid 方塊目標（左鍵按住挖掘） */
    TOOL_BUCKET,   /* 水桶：水目標（右鍵取水入背包） */
    TOOL_BOW,      /* 弓箭：遠處動物目標（左鍵發射箭） */
    TOOL_KNIFE,    /* 刀：近處動物目標（左鍵近戰） */
} OffHandTool;

#endif /* MINECRAFT_H */
