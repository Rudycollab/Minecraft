/*
 * rendering.h - chunk mesh 渲染介面（feat/rendering）
 *
 * 本檔案負責：
 *   - 每 chunk 一份 mesh 快取（不透明 mesh＋水 mesh 兩份）
 *   - 面剔除：只輸出相鄰為空氣或透明方塊的外露face
 *   - 每面定向明暗（上／下／東西／南北亮度不同）
 *   - 髒標記 API：方塊變動後只重建受影響的 chunk
 *   - 水渲染：alpha 混合＋雙面（水中、水面皆可見）
 *
 * 依賴方向：core -> rendering -> blocks。
 * 之後 feat/player 攝影機跨 chunk 時，可在這裡擴充 chunk 載入。
 */
#ifndef RENDERING_H
#define RENDERING_H

#include "Minecraft.h"
#include "blocks.h"

typedef struct Rendering Rendering;

Rendering *Rendering_Create(void);
void       Rendering_Destroy(Rendering *r);

/* 重建所有已載入 chunk 的 mesh（世界生成／載入後呼叫） */
void Rendering_RebuildAll(Rendering *r, const BlockWorld *world);

/* 標記 (x, z) 所在 chunk 需重建；
 * 若位於 chunk 邊界，一併標記相鄰 chunk（其面受此次變動影響） */
void Rendering_MarkDirty(Rendering *r, int x, int z);

/* 重建所有髒 chunk（繪製前每幀呼叫一次） */
void Rendering_Update(Rendering *r, const BlockWorld *world);

/* 繪製所有 chunk mesh（BeginMode3D/EndMode3D 內呼叫）：
 * 先不透明、後水（alpha 混合＋雙面） */
void Rendering_Draw(Rendering *r);

#endif /* RENDERING_H */
