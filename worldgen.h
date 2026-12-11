/*
 * worldgen.h - 世界生成（feat/world-gen）
 *
 * 職責：
 *   - 以 hash-based value noise 疊加八度，產生連貫的地形高度圖
 *   - 分層生成：基岩 -> 石頭 -> 泥土 -> 草地／沙灘，低於海平面填水
 *   - 稀疏樹木生成
 *
 * 本模組只依賴 blocks.h，不依賴核心引擎，方便單元測試與獨立演進。
 */
#ifndef WORLGEN_H
#define WORLGEN_H

#include "blocks.h"

/* ============================================================
 * 地形常數
 * ============================================================ */

/* 海平面高度：y <= SEA_LEVEL 的空中格填水 */
#define WORLDGEN_SEA_LEVEL   4

/* 地形高度範圍（含）：最低 1、最高 20，基岩恆在 y=0 */
#define WORLDGEN_MIN_HEIGHT  1
#define WORLDGEN_MAX_HEIGHT  20

/* 樹木生成間隔：每 200 個草地座標決定一次（約 0.5%，稀疏） */
#define WORLDGEN_TREE_RATE   200

/* ============================================================
 * 公開介面
 * ============================================================ */

/*
 * 在指定 chunk 範圍（含邊界）內生成地形。
 * chunk 坐標以 MC_CHUNK_SIZE（16）為單位，可為負值。
 * 已存在的 chunk 會被覆蓋；呼叫端負責先建立／清理世界。
 */
void WorldGen_Generate(BlockWorld *world,
                       int minChunkX, int maxChunkX,
                       int minChunkZ, int maxChunkZ);

#endif /* WORLGEN_H */