/*
 * fluids.h - 流體擴散與流體墜落介面（fix/block-interaction）
 *
 * 職責：
 *   - 追蹤參與擴散的流體格（玩家放置的源頭及其擴散後代）
 *   - 水每 5 秒向水平四向（+x/-x/+z/-z）各擴散 1 格、無距離上限；
 *     岩漿每 7 秒、距源最多 3 格
 *   - 只擴散進 AIR 格（水與岩漿不互相作用）；擴散格繼承 dist+1，
 *     岩漿達上限即停止，不再向外擴
 *   - 流體墜落：追蹤中的流體格下方為 AIR 時，每 FLUID_FALL_INTERVAL
 *     秒下落 1 格（固體方塊的墜落由 falling.c 負責）
 *   - 自然生成的海水不擴散：掃描時僅註冊與 worldgen 地形不同的
 *     流體格（即玩家動作造成的流體）為源（dist 0）
 *
 * 依賴方向：core -> fluids -> {blocks, worldgen}。
 */
#ifndef FLUIDS_H
#define FLUIDS_H

#include "Minecraft.h"
#include "blocks.h"

/* 擴散參數 */
#define FLUID_WATER_INTERVAL  5.0f   /* 水擴散間隔（秒）；水平四向各 1 格、無上限 */
#define FLUID_LAVA_INTERVAL   7.0f   /* 岩漿擴散間隔（秒）；水平四向各 1 格 */
#define FLUID_LAVA_MAX_DIST   3      /* 岩漿距源最大擴散距離（格） */
#define FLUID_FALL_INTERVAL   0.25f  /* 流體墜落間隔（秒）：下方為 AIR 時下落 1 格 */

typedef struct Fluids Fluids;

/* 擴散格變更回呼（呼叫端標記渲染髒汙等）；y 一併提供備用 */
typedef void (*Fluids_ChangeFn)(void *ctx, int x, int y, int z);

Fluids *Fluids_Create(void);
void    Fluids_Destroy(Fluids *f);

/* 掃描世界，註冊玩家放置的流體為源（dist 0）：
 * 與重生成地形比對後，不同的流體格才註冊。
 * 於世界資料定案後（新建立或讀檔完成）呼叫 */
void Fluids_ScanWorld(Fluids *f, const BlockWorld *world);

/* 註冊玩家剛放置的流體格為源（dist 0）；type 非水／岩漿時忽略 */
void Fluids_RegisterSource(Fluids *f, int x, int y, int z, u8 type);

/* 推進擴散與流體墜落（每幀呼叫，dt 秒）：水與岩漿各自獨立計時，
 * 間隔到期即擴散一步；追蹤中的流體每 FLUID_FALL_INTERVAL 秒檢查墜落；
 * 每個變更格以 onChange 通知 */
void Fluids_Update(Fluids *f, BlockWorld *world, float dt,
                   Fluids_ChangeFn onChange, void *ctx);

#endif /* FLUIDS_H */