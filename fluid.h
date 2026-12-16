/*
 * fluid.h - 流體模擬介面（feat/fluid + feat/lava）
 *
 * 職責：
 *   - 水（BLOCK_WATER）與岩漿（BLOCK_LAVA）的流動模擬：
 *     破壞／放置方塊後，相鄰流體會流入空格（向下流動、水平擴散）。
 *   - 水位系統（水 1..8、岩漿 1..4，最大值為源頭）：限制擴散
 *     距離，避免無限淹水；岩漿另具冷卻延遲，流速較水慢。
 *   - 水＋岩漿反應：岩漿相鄰水時轉化為圓石／黑曜石。
 *   - 點燃：岩漿相鄰的可燃方塊（木頭／樹葉／羊毛）延遲後消失。
 *   - 事件驅動：只模擬受方塊變動影響的流體（工作清單），
 *     靜止水／岩漿池不消耗效能。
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