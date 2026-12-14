/*
 * fluids.h - 流體擴散介面（fix/block-interaction）
 *
 * 職責：
 *   - 追蹤參與擴散的流體格（玩家放置的源頭及其擴散後代）
 *   - 水每 10 秒擴散 1 格、距源最多 7 格；岩漿每 15 秒、最多 3 格
 *   - 擴散方向：優先向下，其次水平四向（+x/-x/+z/-z），永不向上
 *   - 每個流體格每個間隔最多擴散 1 格；擴散格繼承 dist+1，
 *     達上限即停止，不再向外擴
 *   - 水與岩漿不互相作用：只擴散進 AIR 格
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
#define FLUID_WATER_INTERVAL  10.0f  /* 水擴散間隔（秒） */
#define FLUID_LAVA_INTERVAL   15.0f  /* 岩漿擴散間隔（秒） */
#define FLUID_WATER_MAX_DIST  7      /* 水距源最大擴散距離（格） */
#define FLUID_LAVA_MAX_DIST   3      /* 岩漿距源最大擴散距離（格） */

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

/* 推進擴散（每幀呼叫，dt 秒）：水與岩漿各自獨立計時，
 * 間隔到期即擴散一步；每個變更格以 onChange 通知 */
void Fluids_Update(Fluids *f, BlockWorld *world, float dt,
                   Fluids_ChangeFn onChange, void *ctx);

#endif /* FLUIDS_H */