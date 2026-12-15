/*
 * blocks.h - 方塊系統介面（feat/blocks）
 *
 * 本檔案負責：
 *   - BlockID 列舉與方塊屬性表（BlockDef）
 *   - Chunk 儲存（BlockWorld）：依世界座標讀寫方塊
 *   - DDA 射線投射：選取目標方塊（供放置／破壞）
 *   - 物品欄快捷列（Inventory）
 *
 * 依賴方向：core -> blocks。
 * 之後 feat/world-gen 用 BlockWorld_Set 生成地形、
 * feat/rendering 讀 BlockWorld 建 chunk mesh、
 * feat/gui 接手快捷列繪製。
 */
#ifndef BLOCKS_H
#define BLOCKS_H

#include "Minecraft.h"
#include "raylib.h"

/* ============================================================
 * 方塊列舉（自 Minecraft.h 移入，之後在此擴充）
 * ============================================================ */
typedef enum BlockID {
    BLOCK_AIR        = 0,
    BLOCK_STONE      = 1,
    BLOCK_GRASS      = 2,
    BLOCK_DIRT       = 3,
    BLOCK_SAND       = 4,
    BLOCK_WOOD       = 5,
    BLOCK_LEAVES     = 6,
    BLOCK_WATER      = 7,
    BLOCK_LAVA       = 8,
    BLOCK_BEDROCK    = 9,
    /* 動物掉落物（worldgen 不生成；僅由物品欄／掉落取得） */
    BLOCK_WOOL       = 10,  /* 羊毛（羊掉落；可放置） */
    BLOCK_BEEF       = 11,  /* 牛肉（牛掉落；不可放置） */
    BLOCK_PORK       = 12,  /* 豬肉（豬掉落；不可放置） */
    BLOCK_FEATHER    = 13,  /* 羽毛（雞掉落；不可放置） */
} BlockID;

#define BLOCK_ID_COUNT 14

/* 方塊屬性 */
typedef struct BlockDef {
    const char *name;        /* 顯示名稱 */
    Color color;             /* 主色（渲染／快捷列用） */
    bool solid;              /* 阻擋碰撞（feat/physics 使用） */
    bool transparent;        /* 渲染剔除、透光用 */
    bool indestructible;     /* 不可破壞（BEDROCK） */
    bool placeable;          /* 可由物品欄放置（肉／羽毛等掉落物 false） */
    float hardness;          /* 破壞所需秒數（時間條／裂痕進度用；
                              * indestructible 方塊不使用此值） */
} BlockDef;

/* ---- 屬性查詢 ---- */
const BlockDef *Blocks_GetDef(BlockID id);
Color           Blocks_Color(BlockID id);
const char     *Blocks_Name(BlockID id);

/* ============================================================
 * Chunk 儲存
 * ============================================================ */
typedef struct Chunk {
    u8 blocks[MC_CHUNK_SIZE * MC_CHUNK_SIZE * MC_CHUNK_HEIGHT];
} Chunk;

typedef struct BlockWorld BlockWorld;

BlockWorld *BlockWorld_Create(void);
void        BlockWorld_Destroy(BlockWorld *world);

/* 依世界座標讀寫；越界讀回 BLOCK_AIR、寫入忽略 */
u8   BlockWorld_Get(const BlockWorld *world, int x, int y, int z);
void BlockWorld_Set(BlockWorld *world, int x, int y, int z, BlockID id);

/* 列舉已載入 chunk（示範繪製／feat/rendering 使用） */
int          BlockWorld_ChunkCount(const BlockWorld *world);
void         BlockWorld_ChunkCoord(const BlockWorld *world, int i, int *cx, int *cz);
const Chunk *BlockWorld_Chunk(const BlockWorld *world, int i);

/* chunk 內 local 座標讀取（遍歷繪製用；越界回 BLOCK_AIR） */
u8 Chunk_Get(const Chunk *chunk, int lx, int y, int lz);

/* ============================================================
 * 射線投射（DDA）：回傳 dir 方向第一個 solid 方塊
 * （水等流體穿透，不可被選取；供放置／破壞）
 * tOut 非 NULL 時寫入射線到該方塊的距離（與動物射線比較用）
 * ============================================================ */
bool Blocks_Raycast(const BlockWorld *world, Vector3 origin, Vector3 dir,
                    float maxDist, BlockPos *hitBlock, Vector3 *hitNormal,
                    float *tOut);

/* ============================================================
 * 物品欄快捷列＋背包
 *
 * 快捷列只記錄「每格指派哪種方塊」（slots[9]），不再計數；
 * 所有方塊種類的數量統一記錄在背包（Backpack，以 BlockID 索引）。
 * 破壞方塊／動物掉落收入背包（Backpack_Add），
 * 放置／吃肉由背包扣除（Backpack_Consume）。
 * ============================================================ */
#define INV_SLOT_COUNT 9

typedef struct Inventory {
    BlockID slots[INV_SLOT_COUNT]; /* 每格指派的方塊種類（AIR＝空） */
    int selected;   /* 目前選取格 0..8 */
} Inventory;

void    Inv_Init(Inventory *inv);
BlockID Inv_SelectedBlock(const Inventory *inv);

/* ---- 背包：各種類方塊數量的儲存區 ---- */
typedef struct Backpack {
    int counts[BLOCK_ID_COUNT]; /* 以 BlockID 索引；AIR 恆 0 */
} Backpack;

void Backpack_Init(Backpack *bp);
/* 取得背包中該種類的數量（AIR／非法 ID 回 0） */
int  Backpack_Count(const Backpack *bp, BlockID id);
/* 背包加入一個方塊；僅接受合法非 AIR ID，回傳是否成功 */
bool Backpack_Add(Backpack *bp, BlockID id);
/* 由背包扣除一個方塊；數量不足或 ID 非法回傳 false */
bool Backpack_Consume(Backpack *bp, BlockID id);

#endif /* BLOCKS_H */