/*
 * fluid.h - 流體模擬介面（feat/fluid）
 *
 * 職責：
 *   - 水（BLOCK_WATER）的流動模擬：破壞／放置方塊後，
 *     相鄰水會流入空格（向下流動、水平擴散）。
 *   - 水位系統（1..8，8 為源頭）：限制擴散距離，避免無限淹水。
 *   - 事件驅動：只模擬受方塊變動影響的水（工作清單），
 *     靜止水池不消耗效能。
 *
 * 依賴方向：core -> fluid -> blocks/rendering。
 */
#ifndef FLUID_H
#define FLUID_H

#include "Minecraft.h"
#include "blocks.h"
#include "rendering.h"

typedef struct Fluid Fluid;

Fluid *Fluid_Create(void);
void   Fluid_Destroy(Fluid *f);

/* 方塊在 (x,y,z) 變動後呼叫：喚醒附近的水進入模擬 */
void   Fluid_Notify(Fluid *f, BlockWorld *world, int x, int y, int z);

/* 每幀呼叫：處理工作清單中的水（有限預算），變動處標記 chunk 髒 */
void   Fluid_Update(Fluid *f, BlockWorld *world, Rendering *renderer);

#endif /* FLUID_H */