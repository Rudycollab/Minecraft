/*
 * falling.h - 固體方塊墜落介面（fix/falling-physics）
 *
 * 職責：
 *   - 事件觸發的重力：非基岩固體方塊（樹葉除外，葉不墜落留滯原地）
 *     在失去支撐時下落
 *   - 黏附規則：方塊群組（6 面連通之可墜落固體）中任一成員有錨定點
 *     （下方非 AIR 且非可墜落固體、世界底、或相鄰基岩）即整組穩定；
 *     完全懸空之群組整體註冊墜落
 *   - 只在玩家破壞（檢查被挖格 6 個相鄰格）或放置（檢查放置格群組）
 *     時重新檢查，天然地形不會自爆
 *   - 墜落中方塊每 FALLING_STEP_INTERVAL 秒下落 1 格，
 *     下方變為非 AIR（固體或流體）即著地停止
 *   - FallStep 每趟依 y 由小而大排序，確保直列由下往上搬移不破形
 *   - 支援與流體互不干預：流體流動由 fluid.c 負責，本模組只處理固體
 *
 * 依賴方向：core -> falling -> blocks。
 */
#ifndef FALLING_H
#define FALLING_H

#include "Minecraft.h"
#include "blocks.h"

#define FALLING_STEP_INTERVAL 0.25f  /* 墜落方塊下落間隔（秒） */
#define FALLING_MAX_ENTRIES   4096   /* 同時墜落方塊上限 */
#define FALLING_GROUP_MAX     4096   /* 單次 BFS 群組掃描上限 */

typedef struct Falling Falling;

/* 墜落格變更回呼（呼叫端標記渲染髒汙等） */
typedef void (*Falling_ChangeFn)(void *ctx, int x, int y, int z);

Falling *Falling_Create(void);
void     Falling_Destroy(Falling *f);

/* 方塊變更事件通知（於 BlockWorld_Set 成功後呼叫）：
 * placed = true：檢查放置格所屬群組，無錨定點即整體註冊
 * placed = false：檢查被挖格 6 個相鄰格，對各可墜落固體相鄰格
 *   執行群組檢查，無錨定點之群組整體註冊 */
void Falling_Notice(Falling *f, const BlockWorld *world,
                    int x, int y, int z, bool placed);

/* 推進墜落（每幀呼叫，dt 秒）：計時到期時每個墜落方塊下落 1 格；
 * 每個變更格以 onChange 通知 */
void Falling_Update(Falling *f, BlockWorld *world, float dt,
                    Falling_ChangeFn onChange, void *ctx);

#endif /* FALLING_H */