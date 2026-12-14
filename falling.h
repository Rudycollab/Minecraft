/*
 * falling.h - 固體方塊墜落介面（fix/block-interaction）
 *
 * 職責：
 *   - 事件觸發的重力：非基岩固體方塊（含樹葉）下方為 AIR 時下落
 *   - 只在玩家破壞（掃描被挖格上方的直線列）或放置（檢查放置格
 *     本身）時重新檢查支撐，世界生成後的天然地形與樹木不會自爆；
 *     讀檔時也不掃描（半空中斷的方塊保持原狀直到下次事件）
 *   - 墜落中的方塊每 FALLING_STEP_INTERVAL 秒下落 1 格，
 *     下方變為非 AIR（固體或流體）即著地停止
 *   - 方塊搬移後，其讓出的格上方若為可墜落固體則續行註冊
 *     （直向連鎖崩塌）；著地不再往上註冊
 *   - 支援與流體互不干預：流體墜落由 fluids.c 負責
 *
 * 依賴方向：core -> falling -> blocks。
 */
#ifndef FALLING_H
#define FALLING_H

#include "Minecraft.h"
#include "blocks.h"

#define FALLING_STEP_INTERVAL 0.25f  /* 墜落方塊下落間隔（秒） */
#define FALLING_MAX_ENTRIES   4096   /* 同時墜落方塊上限 */

typedef struct Falling Falling;

/* 墜落格變更回呼（呼叫端標記渲染髒汙等）；y 一併提供備用 */
typedef void (*Falling_ChangeFn)(void *ctx, int x, int y, int z);

Falling *Falling_Create(void);
void     Falling_Destroy(Falling *f);

/* 方塊變更事件通知（於 BlockWorld_Set 成功後呼叫）：
 * placed = true：檢查放置格本身，下方為 AIR 即註冊墜落
 * placed = false：破壞後掃描 (x, y+1..MC_CHUNK_HEIGHT-1, z) 直列，
 *   註冊所有下方為 AIR 的可墜落固體 */
void Falling_Notice(Falling *f, const BlockWorld *world,
                    int x, int y, int z, bool placed);

/* 推進墜落（每幀呼叫，dt 秒）：計時到期時每個墜落方塊下落 1 格；
 * 每個變更格（新位置與讓出的舊位置）以 onChange 通知 */
void Falling_Update(Falling *f, BlockWorld *world, float dt,
                    Falling_ChangeFn onChange, void *ctx);

#endif /* FALLING_H */