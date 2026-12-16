/*
 * core.c - 核心引擎：視窗、主迴圈、狀態機（feat/core）
 *          ＋方塊互動接線（feat/blocks）
 *
 * 本檔案負責：
 *   - 視窗初始化與清理
 *   - 主迴圈：更新 -> 繪製（目標 60 FPS）
 *   - 依遊戲狀態（GameState）分派更新與繪製
 *   - 方塊世界建立、選取目標、放置／破壞、物品欄快捷列
 *
 * 註：玩家控制已模組化（player.c，feat/player：視角、行走、疾跑、
 * 跳躍、頭部搖晃）；物理核心在 physics.c（feat/physics）。
 * HUD／快捷列／準星、主選單、暫停選單與背包畫面在 gui.c（feat/gui）；
 * 啟動後先進主選單，ESC 於遊戲中切換暫停選單，B 開啟背包畫面
 * （世界暫停；自背包選取方塊種類指派至快捷列格）。
 * 地形生成已接入（worldgen.c，feat/world-gen）；
 * chunk mesh 繪製已接入（rendering.c，feat/rendering）。
 * 存檔／讀檔已接入（save.c，feat/save-load）：啟動時自動載入、
 * 離開時自動儲存。
 * 音效已接入（audio.c，feat/audio）：程序化合成的方塊破壞／放置、
 * 腳步、跳躍、落地與 UI 點擊音效。
 * 視窗可調整大小／最大化（FLAG_WINDOW_RESIZABLE），F11 切換全螢幕。
 */
#include "core.h"
#include "Minecraft.h"
#include "blocks.h"
#include "worldgen.h"
#include "rendering.h"
#include "player.h"
#include "save.h"
#include "gui.h"
#include "audio.h"
#include "mobs.h"
#include "fluid.h"
#include "falling.h"
#include "craft.h"
#include "raylib.h"
#include "raymath.h"
#include <math.h>
#include <stdio.h>

/* ============================================================
 * 箭矢（feat/tools）：直線飛行、無重力、命中動物或方塊消滅
 * ============================================================ */
#define ARROW_MAX   8        /* 同時存在的箭矢上限 */
#define ARROW_SPEED 20.0f    /* 飛行速度（格/秒） */
#define ARROW_RANGE 30.0f    /* 最大飛行距離（格） */
#define ARROW_DMG   4.0f     /* 命中動物傷害 */
#define KNIFE_DMG   3.0f     /* 近戰傷害 */
#define KNIFE_CD    0.5f     /* 近戰冷卻（秒） */
#define KNIFE_RANGE 3.0f     /* 近戰距離（格） */

typedef struct Arrow {
    Vector3 pos;
    Vector3 vel;
    float   life;   /* 剩餘生命（秒）；<=0 消滅 */
} Arrow;

/* ============================================================
 * 物品掉落物（feat/drops）：破壞方塊後在原地生成小方塊掉落物，
 * 受重力落下、著地後上下漂浮，玩家靠近時自動收入背包。
 * ============================================================ */
#define MAX_DROPS      64    /* 同時存在的掉落物上限 */
#define DROP_SIZE      0.28f /* 掉落物方塊邊長 */
#define DROP_PICKUP_R  1.6f  /* 拾取半徑（格） */
#define DROP_DELAY     0.5f  /* 生成後可拾取前的延遲（秒） */
#define DROP_GRAVITY   18.0f /* 重力加速度（格/秒²） */
#define DROP_MAX_VY    10.0f /* 終端速度（防止高速穿透地板） */
#define DROP_BOB_AMP   0.07f /* 著地後漂浮振幅 */
#define DROP_BOB_HZ    1.8f  /* 漂浮頻率（Hz） */
#define DROP_BURN_TIME 0.45f /* 掉入岩漿後燒毀所需時間（秒） */

typedef struct Drop {
    Vector3 pos;      /* 掉落物方塊中心位置 */
    float   vy;       /* 垂直速度（重力） */
    bool    grounded; /* 是否已著地（著地後改播漂浮動畫） */
    float   age;      /* 生成後經過時間（秒） */
    float   burnTimer;/* 剩餘燃燒時間（秒；>0 表示正在岩漿中燃燒） */
    BlockID item;     /* 掉落物種類 */
} Drop;

/* ============================================================
 * 遊戲狀態（之後各子系統將嵌入此結構）
 * ============================================================ */
typedef struct Game {
    GameState   state;
    Player      player;          /* 玩家控制（feat/player） */
    Camera3D    camera;
    BlockWorld *world;         /* 方塊世界儲存（feat/blocks） */
    Rendering  *renderer;      /* chunk mesh 渲染（feat/rendering） */
    Inventory   inv;           /* 物品欄快捷列（feat/blocks） */
    MobSystem   mobs;          /* 動物系統（feat/mobs） */
    Fluid      *fluid;         /* 流體模擬（feat/fluid） */
    Falling    *falling;       /* 固體方塊墜落（fix/falling-physics） */
    bool        hasHit;        /* 是否正選取到方塊 */
    BlockPos    hitBlock;      /* 選取中方塊座標 */
    Vector3     hitNormal;     /* 選取方塊被進入的面（放置往外推用） */
    float       hitDist;       /* 選取方塊的射線距離（動物優先序比較用） */
    bool        mining;        /* 是否正持續破壞（左鍵按住中） */
    BlockPos    mineBlock;     /* 目前破壞中的方塊座標 */
    float       mineProgress;  /* 破壞進度（已累積秒數） */
    float       mineFrac;      /* 破壞進度比例 0..1（HUD／裂痕用） */
    bool        noSave;        /* 不存檔離開（暫停選單選擇） */
    bool        cursorCaptured; /* 游標目前是否已鎖定（PLAYING 時） */
    float       stepTimer;      /* 腳步節奏計時器（feat/audio） */
    /* ---- 副手拿道具（feat/tools） ---- */
    OffHandTool tool;          /* 目前副手道具（依目標自動切換） */
    int         mobTarget;     /* 動物目標索引（-1 無） */
    float       mobDist;       /* 動物目標距離 */
    bool        fluidHit;      /* 射線是否命中流體（水／岩漿，水桶目標） */
    BlockPos    fluidTarget;   /* 流體目標座標 */
    float       fluidDist;     /* 流體目標距離 */
    u8          fluidId;       /* 流體種類（BLOCK_WATER／BLOCK_LAVA） */
    float       knifeCd;       /* 近戰冷卻剩餘秒數 */
    Arrow       arrows[ARROW_MAX]; /* 飛行中箭矢 */
    int         arrowCount;    /* 目前箭矢數量 */
    Drop        drops[MAX_DROPS];  /* 物品掉落物（feat/drops） */
    int         dropCount;     /* 目前掉落物數量 */

    Backpack    bp;            /* 背包（儲存所有方塊種類與數量，BlockID 索引） */
    int         bpHeld;        /* 背包畫面目前拿起的方塊 ID（-1＝未拿起） */
    Vector3     spawnPos;      /* 出生點（feat/health：死亡重生位置） */
} Game;

/* ============================================================
 * 物品掉落物（feat/drops）：生成與更新
 * ============================================================ */

/* 指定方塊位置生成掉落物（輕微上彈後受重力落下） */
static void Drops_Spawn(Game *game, BlockPos pos, BlockID item)
{
    if (game->dropCount >= MAX_DROPS) {
        /* 上限已達：直接收入背包（不丟棄玩家的掉落物） */
        Backpack_Add(&game->bp, item);
        return;
    }
    Drop *d = &game->drops[game->dropCount++];
    d->pos      = (Vector3){ pos.x + 0.5f, pos.y + 0.35f, pos.z + 0.5f };
    d->vy       = 2.2f;   /* 輕微上彈 */
    d->grounded = false;
    d->age      = 0.0f;
    d->burnTimer = 0.0f;
    d->item     = item;
}

/* 指定座標的方塊是否為 solid（越界／空氣視為非 solid） */
static bool Drops_SolidAt(const Game *game, int x, int y, int z)
{
    if (y < 0) return false;
    BlockID b = BlockWorld_Get(game->world, x, y, z);
    return b != BLOCK_AIR && Blocks_GetDef(b)->solid;
}

/* 更新掉落物：重力落下 → 著地後漂浮 → 玩家靠近時收入背包。
 * 於 UpdatePlaying 呼叫（世界暫停時掉落物凍結）。 */
static void UpdateDrops(Game *game, float dt)
{
    if (dt > 0.05f) dt = 0.05f;   /* 夾限：LAG 幀防止穿透地板 */

    /* 玩家拾取參考點：身體中心 */
    Vector3 pc = game->player.body.pos;
    pc.y += game->player.body.height * 0.5f;

    for (int i = 0; i < game->dropCount; ) {
        Drop *d = &game->drops[i];
        d->age += dt;

        /* 岩漿燃燒（feat/health）：掉落物位於岩漿中即點燃，短時間後燒毀；
         * 燃燒期間不作重力／拾取，渲染時縮小＋轉橘紅 */
        if (d->burnTimer > 0.0f) {
            d->burnTimer -= dt;
            if (d->burnTimer <= 0.0f) {         /* 燒毀完成：移除 */
                game->drops[i] = game->drops[--game->dropCount];
                continue;   /* 不推進 i：重新處理自尾端換入的元素 */
            }
            i++;
            continue;
        }
        if (BlockWorld_Get(game->world,
                           (int)floorf(d->pos.x),
                           (int)floorf(d->pos.y),
                           (int)floorf(d->pos.z)) == BLOCK_LAVA) {
            d->burnTimer = DROP_BURN_TIME;      /* 進入岩漿：點燃 */
            i++;
            continue;
        }

        if (d->grounded) {
            /* 著地中：支撐方塊被移除（如玩家挖掉）時重新落下 */
            int by = (int)floorf(d->pos.y - DROP_SIZE * 0.5f - 0.001f);
            if (!Drops_SolidAt(game, (int)floorf(d->pos.x), by,
                               (int)floorf(d->pos.z)))
                d->grounded = false;
        } else {
            /* 重力落下：方塊底部進入 solid 方塊即著地 */
            d->vy -= DROP_GRAVITY * dt;
            if (d->vy < -DROP_MAX_VY) d->vy = -DROP_MAX_VY;
            d->pos.y += d->vy * dt;
            if (d->vy < 0.0f) {
                int by = (int)floorf(d->pos.y - DROP_SIZE * 0.5f);
                if (Drops_SolidAt(game, (int)floorf(d->pos.x), by,
                                  (int)floorf(d->pos.z))) {
                    d->pos.y = (float)by + 1.0f + DROP_SIZE * 0.5f;
                    d->vy = 0.0f;
                    d->grounded = true;
                }
            }
        }

        /* 拾取：延遲後玩家靠近即收入背包並移除 */
        if (d->age >= DROP_DELAY &&
            Vector3Distance(d->pos, pc) <= DROP_PICKUP_R) {
            Backpack_Add(&game->bp, d->item);
            game->drops[i] = game->drops[--game->dropCount];
            continue;   /* 不推進 i：重新處理自尾端換入的元素 */
        }
        i++;
    }
}

/* ============================================================
 * 生命（feat/health）：溺水／岩漿傷害、氧氣、自動回復、死亡重生
 * ============================================================ */

/* 取世界座標（浮點）處的方塊 ID */
static BlockID BlockAtVec(const BlockWorld *world, Vector3 v)
{
    return BlockWorld_Get(world, (int)floorf(v.x), (int)floorf(v.y),
                          (int)floorf(v.z));
}

/* 玩家頭部（眼睛位置）是否浸在水裡 → 溺水判定 */
static bool PlayerHeadInWater(const Game *game)
{
    Vector3 eye = Physics_EyePos(&game->player.body);
    return BlockAtVec(game->world, eye) == BLOCK_WATER;
}

/* 玩家身體是否接觸岩漿（頭／身／腳任一為岩漿 → 燃燒判定） */
static bool PlayerInLava(const Game *game)
{
    const Player *p = &game->player;
    Vector3 eye  = Physics_EyePos(&p->body);
    Vector3 mid  = { p->body.pos.x, p->body.pos.y + p->body.height * 0.5f,
                     p->body.pos.z };
    Vector3 feet = { p->body.pos.x, p->body.pos.y + 0.1f, p->body.pos.z };
    return BlockAtVec(game->world, eye)  == BLOCK_LAVA ||
           BlockAtVec(game->world, mid)  == BLOCK_LAVA ||
           BlockAtVec(game->world, feet) == BLOCK_LAVA;
}

/* 玩家身體是否浸在水或岩漿中（供水中／岩漿挖掘減慢判定） */
static bool PlayerInLiquid(const Game *game)
{
    const Player *p = &game->player;
    Vector3 eye  = Physics_EyePos(&p->body);
    Vector3 mid  = { p->body.pos.x, p->body.pos.y + p->body.height * 0.5f,
                     p->body.pos.z };
    Vector3 feet = { p->body.pos.x, p->body.pos.y + 0.1f, p->body.pos.z };
    BlockID be = BlockAtVec(game->world, eye);
    BlockID bm = BlockAtVec(game->world, mid);
    BlockID bf = BlockAtVec(game->world, feet);
    return be == BLOCK_WATER || be == BLOCK_LAVA ||
           bm == BLOCK_WATER || bm == BLOCK_LAVA ||
           bf == BLOCK_WATER || bf == BLOCK_LAVA;
}

/* 更新生命：回傳 true 表示玩家死亡（生命歸零）。
 * 氧氣：水中消耗、離開水恢復；岩漿直接扣血；氧氣耗盡後溺水扣血；
 * 安全且受傷過一段延遲後緩慢自動回復。 */
static bool UpdateHealth(Game *game, float dt)
{
    Player *p = &game->player;
    bool inLava   = PlayerInLava(game);
    bool headWater = PlayerHeadInWater(game);

    /* 氧氣：水中消耗、離開水恢復 */
    if (headWater) {
        p->air -= MC_AIR_DRAIN_RATE * dt;
        if (p->air < 0.0f) p->air = 0.0f;
    } else {
        p->air += MC_AIR_REFILL_RATE * dt;
        if (p->air > MC_PLAYER_MAX_AIR) p->air = MC_PLAYER_MAX_AIR;
    }

    float dmg = 0.0f;
    if (inLava) {
        dmg += MC_LAVA_DPS * dt;                    /* 岩漿：快速傷害 */
    } else if (headWater && p->air <= 0.0f) {
        dmg += MC_DROWN_DPS * dt;                   /* 氧氣耗盡：溺水 */
    }

    /* 受傷抖動特效倒數（feat/health）：受傷時重置、離開危險後衰減 */
    if (p->hurtTimer > 0.0f) p->hurtTimer -= dt;

    if (dmg > 0.0f) {
        p->health -= dmg;
        p->regenTimer = MC_REGEN_DELAY;             /* 受傷重置回復倒數 */
        p->hurtTimer = MC_HURT_TIME;                /* 持續受傷＝持續抖動 */
        p->hurtSoundCd -= dt;
        if (p->hurtSoundCd <= 0.0f) {               /* 週期性疼痛悶哼 */
            Audio_PlayHurt();
            p->hurtSoundCd = MC_HURT_SOUND_GAP;
        }
    } else {
        p->hurtSoundCd = 0.0f;                      /* 安全時重置，下次受傷立即發聲 */
        if (p->regenTimer > 0.0f) {
            p->regenTimer -= dt;                    /* 回復延遲倒數 */
        } else if (p->health < MC_PLAYER_MAX_HEALTH) {
            p->health += MC_REGEN_RATE * dt;        /* 安全時緩慢回復 */
            if (p->health > MC_PLAYER_MAX_HEALTH)
                p->health = MC_PLAYER_MAX_HEALTH;
        }
    }

    return p->health <= 0.0f;
}

/* 在 (x, z) 由上往下找安全站立高度（第一個 solid 方塊頂部）；找不到回 -1 */
static float FindSafeSpawnY(const BlockWorld *world, int x, int z)
{
    for (int y = MC_CHUNK_HEIGHT - 1; y >= 0; y--) {
        BlockID b = BlockWorld_Get(world, x, y, z);
        if (b != BLOCK_AIR && Blocks_GetDef(b)->solid)
            return (float)y + 1.0f;                 /* 站於此方塊頂部 */
    }
    return -1.0f;
}

/* 死亡重生：回到出生點（安全高度）、補滿生命氧氣、保留視角水平方向 */
static void RespawnPlayer(Game *game)
{
    int   sx = (int)floorf(game->spawnPos.x);
    int   sz = (int)floorf(game->spawnPos.z);
    float sy = FindSafeSpawnY(game->world, sx, sz);
    if (sy < 0.0f) sy = game->spawnPos.y;           /* 找不到用原出生高度 */

    float keepYaw = game->player.yaw;
    Player_Init(&game->player, game->spawnPos.x, sy + 0.1f,
                game->spawnPos.z, keepYaw, 0.0f);
    game->mining = false;
    game->mineProgress = 0.0f;
    game->mineFrac = 0.0f;
}

/* ============================================================
 * 初始化 / 清理
 * ============================================================ */
static bool InitGame(Game *game)
{
    /* raylib 的 GLFW 後端預設 GLFW_RESIZABLE=FALSE，
     * 視窗無法拖曳調整大小或最大化；
     * 必須在 InitWindow 前宣告 FLAG_WINDOW_RESIZABLE */
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(MC_SCREEN_WIDTH, MC_SCREEN_HEIGHT, MC_NAME);
    /* raylib 預設 exitKey 為 ESC（直接關閉程式），
     * 與「ESC 暫停」衝突；停用後改由視窗 X 按鈕或選單離開 */
    SetExitKey(0);
    SetTargetFPS(MC_TARGET_FPS);

    /* UI 字型（feat/gui）：外部fonts/ui.ttf，失敗退回預設字型 */
    Gui_LoadFont("external/fonts/ui.ttf");

    /* 音效（feat/audio）：程序化合成的短音效；無音訊裝置時自動停用 */
    Audio_Init();

    game->state = STATE_MENU;
    game->noSave = false;
    game->cursorCaptured = false;
    game->stepTimer = 0.0f;
    game->mining = false;
    game->mineProgress = 0.0f;
    game->mineFrac = 0.0f;
    game->mineBlock = (BlockPos){ 0, 0, 0 };
    /* 選取狀態初始為「未命中」（feat/core）：避免首次 UpdateSelection 前
     * 繪製／互動讀到未初始化記憶體 */
    game->hasHit = false;
    game->hitBlock = (BlockPos){ 0, 0, 0 };
    game->hitNormal = (Vector3){ 0.0f, 1.0f, 0.0f };
    game->hitDist = 0.0f;
    game->tool = TOOL_NONE;
    game->mobTarget = -1;
    game->mobDist = 0.0f;
    game->fluidHit = false;
    game->fluidTarget = (BlockPos){ 0, 0, 0 };
    game->fluidDist = 0.0f;
    game->fluidId = BLOCK_AIR;
    game->knifeCd = 0.0f;
    game->arrowCount = 0;
    game->dropCount = 0;

    /* 背包：初始為空（所有種類數量 0）；bpHeld＝未拿起 */
    Backpack_Init(&game->bp);
    game->bpHeld = -1;

    game->world = BlockWorld_Create();
    game->fluid = Fluid_Create();
    game->falling = Falling_Create();
    game->renderer = Rendering_Create();
    /* 啟動配置守護：任一子系統建立失敗（記憶體不足）即回收已建立者並報錯，
     * 避免後續以 NULL 指標執行 */
    if (!game->world || !game->fluid || !game->falling || !game->renderer) {
        TraceLog(LOG_ERROR, "InitGame：記憶體不足，無法初始化");
        Rendering_Destroy(game->renderer);
        Falling_Destroy(game->falling);
        Fluid_Destroy(game->fluid);
        BlockWorld_Destroy(game->world);
        return false;
    }

    /* 地形生成（feat/world-gen）：初始載入 9x9 chunk（半徑 MC_WORLD_RADIUS） */
    WorldGen_Generate(game->world, -MC_WORLD_RADIUS, MC_WORLD_RADIUS,
                      -MC_WORLD_RADIUS, MC_WORLD_RADIUS);

    /* 存檔讀取（feat/save-load）：有存檔檔還原玩家／物品欄／背包／
     * 方塊差異／動物；失敗（無檔案或損毀）時重生成地形還原全新世界，
     * 再走預設初始化 */
    bool mobsLoaded = false;
    if (Load_Game(SAVE_FILE, game->world, &game->player, &game->inv,
                  &game->bp, &game->mobs, &mobsLoaded)) {
        TraceLog(LOG_INFO, "已載入存檔：%s", SAVE_FILE);
    } else {
        WorldGen_Generate(game->world, -MC_WORLD_RADIUS, MC_WORLD_RADIUS,
                          -MC_WORLD_RADIUS, MC_WORLD_RADIUS); /* 清除可能的部分載入痕跡 */
        Inv_Init(&game->inv);
        /* 玩家（feat/player）：自高處生成，靠重力落地 */
        Player_Init(&game->player, 8.0f, 24.0f, 8.0f, 0.0f, -25.0f);
    }

    /* 出生點（feat/health）：以目前位置為死亡重生位置 */
    game->spawnPos = game->player.body.pos;

    /* 動物（feat/mobs）：v3 存檔含動物資料時直接使用；
     * 無存檔或舊版存檔（v1/v2）時於地表隨機生成 */
    if (!mobsLoaded)
        Mobs_Init(&game->mobs, game->world);
    /* 補充生成／繁殖計時器（存檔不含此欄位）：新世界路徑已由 Mobs_Init
     * 設定，存檔載入路徑於此補上，確保載入後也有防滅絕補充生成與繁殖 */
    game->mobs.respawnTimer = MOBS_RESPAWN_INTERVAL;
    game->mobs.breedTimer = MOBS_BREED_INTERVAL;

    /* 固體方塊墜落（fix/falling-physics）：事件觸發，已於啟動時建立；
     * 世界生成後不掃描（天然地形不會自體崩塌） */

    /* chunk mesh 渲染（feat/rendering）：世界資料定案後重建全部 */
    Rendering_RebuildAll(game->renderer, game->world);

    game->camera = (Camera3D){
        .position = Player_CamPos(&game->player),
        .target   = (Vector3){ 0.0f, 8.0f, 0.0f },
        .up       = (Vector3){ 0.0f, 1.0f, 0.0f },
        .fovy     = 70.0f,
        .projection = CAMERA_PERSPECTIVE,
    };
    return true;
}

static void ShutdownGame(Game *game, bool doSave)
{
    /* 存檔（feat/save-load）：離開時儲存；
     * 暫停選單「不存檔離開」時跳過，其餘（關閉視窗／選單離開）皆存 */
    if (doSave) {
        if (Save_Game(SAVE_FILE, game->world, &game->player, &game->inv,
                      &game->bp, &game->mobs))
            TraceLog(LOG_INFO, "已儲存：%s", SAVE_FILE);
        else
            TraceLog(LOG_WARNING, "存檔失敗：%s", SAVE_FILE);
    }

    Gui_UnloadFont();
    Rendering_Destroy(game->renderer);
    Fluid_Destroy(game->fluid);
    Falling_Destroy(game->falling);
    BlockWorld_Destroy(game->world);
    Audio_Shutdown();
    CloseWindow();
}

/* ============================================================
 * 更新：狀態機分派
 * ============================================================ */

/* ============================================================
 * 流體 aware 射線（feat/tools + feat/lava）：Blocks_Raycast 會穿透流體，
 * 水桶取水／取岩漿需沿射線取樣找第一個水或岩漿方塊；遇 solid 方塊即停止
 * （流體在固體後方不可取）。取樣步長 0.1 格。
 * idOut 非 NULL 時寫入命中的流體種類（BLOCK_WATER／BLOCK_LAVA）。
 * ============================================================ */
static bool FluidRaycast(const BlockWorld *world, Vector3 origin, Vector3 dir,
                         float maxDist, BlockPos *out, float *tOut, u8 *idOut)
{
    if (Vector3LengthSqr(dir) < 1e-8f) return false;
    Vector3 d = Vector3Normalize(dir);

    for (float t = 0.0f; t <= maxDist; t += 0.1f) {
        Vector3 p = Vector3Add(origin, Vector3Scale(d, t));
        int bx = (int)floorf(p.x);
        int by = (int)floorf(p.y);
        int bz = (int)floorf(p.z);
        u8 id = BlockWorld_Get(world, bx, by, bz);
        if (Blocks_GetDef(id)->solid) return false;  /* 固體擋住 */
        if (id == BLOCK_WATER || id == BLOCK_LAVA) {
            if (out)   *out   = (BlockPos){ bx, by, bz };
            if (tOut)  *tOut  = t;
            if (idOut) *idOut = id;
            return true;
        }
    }
    return false;
}

/* 選取目標更新：DDA 射線投射＋動物／流體射線，自動切換副手道具 */
static void UpdateSelection(Game *game)
{
    Vector3 dir = Player_Dir(&game->player);
    game->hasHit = Blocks_Raycast(game->world, game->camera.position, dir,
                                  MC_REACH_DIST, &game->hitBlock,
                                  &game->hitNormal, &game->hitDist);

    /* 動物射線（AABB） */
    float mobT = 0.0f;
    int mobIdx = Mobs_Raycast(&game->mobs, game->camera.position, dir,
                              MC_REACH_DIST, &mobT);
    game->mobTarget = mobIdx;
    game->mobDist   = mobT;

    /* 流體射線（水桶目標：水或岩漿） */
    float ft = 0.0f;
    game->fluidHit = FluidRaycast(game->world, game->camera.position, dir,
                                  MC_REACH_DIST, &game->fluidTarget, &ft,
                                  &game->fluidId);
    game->fluidDist = ft;

    /* 自動切換：動物優先（近→刀、遠→弓），其次流體→水桶，
     * 再次 solid 方塊→鎬，無目標→空手 */
    if (mobIdx >= 0 && (!game->hasHit || mobT <= game->hitDist)) {
        game->tool = (mobT < KNIFE_RANGE) ? TOOL_KNIFE : TOOL_BOW;
    } else if (game->fluidHit && (!game->hasHit || ft <= game->hitDist)) {
        game->tool = TOOL_BUCKET;
    } else if (game->hasHit) {
        game->tool = TOOL_PICKAXE;
    } else {
        game->tool = TOOL_NONE;
    }
}

/* 重設破壞進度（放開／換目標／破壞完成時） */
static void ResetMining(Game *game)
{
    game->mining = false;
    game->mineProgress = 0.0f;
    game->mineFrac = 0.0f;
}

/* 目標方塊是否與玩家 AABB 重疊：防止把方塊放進自己身體裡。
 * 玩家 AABB 以腳底中心為基準（halfWidth 水平半徑、height 高度），
 * 目標方塊為 target 起算的單位立方。用 eps 避免貼合邊界誤判。 */
static bool BlockOverlapsPlayer(const Player *player, BlockPos target)
{
    const PhysicsBody *b = &player->body;
    const float eps = 1e-4f;
    float px0 = b->pos.x - b->halfWidth, px1 = b->pos.x + b->halfWidth;
    float py0 = b->pos.y,                py1 = b->pos.y + b->height;
    float pz0 = b->pos.z - b->halfWidth, pz1 = b->pos.z + b->halfWidth;
    return px0 < (float)target.x + 1.0f - eps && px1 > (float)target.x + eps &&
           py0 < (float)target.y + 1.0f - eps && py1 > (float)target.y + eps &&
           pz0 < (float)target.z + 1.0f - eps && pz1 > (float)target.z + eps;
}

/* 左鍵持續破壞（鎬）、近戰（刀）、發射箭矢（弓）；
 * 右鍵：水桶取水優先，其次餵食動物／放置方塊 */
static void UpdateBlockInteraction(Game *game)
{
    /* ---- 左鍵 ---- */
    if (game->tool == TOOL_PICKAXE) {
        /* 鎬：按住持續破壞，進度依 hardness 累積 */
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            ResetMining(game);
        } else if (game->hasHit) {
            u8 id = BlockWorld_Get(game->world,
                                   game->hitBlock.x, game->hitBlock.y,
                                   game->hitBlock.z);
            const BlockDef *def = Blocks_GetDef(id);

            /* 目標換格：進度重設 */
            if (game->mining &&
                (game->mineBlock.x != game->hitBlock.x ||
                 game->mineBlock.y != game->hitBlock.y ||
                 game->mineBlock.z != game->hitBlock.z))
                ResetMining(game);

            if (!def->indestructible && def->hardness > 0.0f) {
                game->mining = true;
                game->mineBlock = game->hitBlock;

                /* 工具加速（feat/craft）：快捷列選取鎬／鏟子時加快挖掘。
                 * 鎬對所有方塊有效；鏟子對泥土／草／沙有效。
                 * 速度 = 1 + 0.5 × 工具階（木 1.5、石 2.0、鐵 2.5） */
                float speed = 1.0f;
                BlockID sel = Inv_SelectedBlock(&game->inv);
                int tier = Blocks_ToolTier(sel);
                if (tier > 0 &&
                    (Blocks_IsPickaxe(sel) ||
                     (Blocks_IsShovel(sel) &&
                      (id == BLOCK_DIRT || id == BLOCK_GRASS ||
                       id == BLOCK_SAND))))
                    speed = 1.0f + 0.5f * (float)tier;

                /* 水中／岩漿挖掘減慢（feat/health）：液體中挖掘速度降低 */
                if (PlayerInLiquid(game))
                    speed *= MC_MINE_LIQUID_MULT;

                game->mineProgress += GetFrameTime() * speed;
                game->mineFrac = game->mineProgress / def->hardness;
                if (game->mineFrac > 1.0f) game->mineFrac = 1.0f;

                if (game->mineProgress >= def->hardness) {
                    /* 破壞完成：移除方塊＋生成掉落物＋音效，重設進度 */
                    BlockWorld_Set(game->world,
                                   game->hitBlock.x, game->hitBlock.y,
                                   game->hitBlock.z, BLOCK_AIR);
                    Rendering_MarkDirty(game->renderer,
                                        game->hitBlock.x, game->hitBlock.z);
                    Fluid_Notify(game->fluid, game->world,
                                 game->hitBlock.x, game->hitBlock.y, game->hitBlock.z);
                    /* 物品掉落物（feat/drops）：不直接入背包，
                     * 生成漂浮掉落物供玩家靠近拾取 */
                    Drops_Spawn(game, game->hitBlock, Blocks_DropFor(id));
                    Audio_PlayBreak(id);
                    /* 重力（fix/falling-physics）：檢查被挖格 6 相鄰格群組 */
                    Falling_Notice(game->falling, game->world,
                                   game->hitBlock.x, game->hitBlock.y,
                                   game->hitBlock.z, false);
                    ResetMining(game);
                }
            } else {
                /* 不可破壞／流體：不顯示進度 */
                ResetMining(game);
            }
        } else {
            ResetMining(game);
        }
    } else {
        /* 非鎬工具：不累積破壞進度 */
        ResetMining(game);
    }

    /* 刀：近戰動物（左鍵按住，有冷卻）；
     * 冷卻於持刀期間持續遞減（放開滑鼠不重置，避免連點超出冷卻），
     * 切換至其他道具時重置 */
    if (game->tool == TOOL_KNIFE) {
        if (game->knifeCd > 0.0f) game->knifeCd -= GetFrameTime();
        if (game->mobTarget >= 0 &&
            IsMouseButtonDown(MOUSE_BUTTON_LEFT) &&
            game->knifeCd <= 0.0f) {
            Mobs_Damage(&game->mobs, game->mobTarget, KNIFE_DMG, &game->bp);
            game->knifeCd = KNIFE_CD;
            game->mobTarget = -1;   /* 動物可能已死亡移除，索引失效 */
        }
    } else {
        game->knifeCd = 0.0f;
    }

    /* 弓：左鍵按下發射箭矢（每次點擊一發） */
    if (game->tool == TOOL_BOW && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (game->arrowCount < ARROW_MAX) {
            Vector3 dir = Player_Dir(&game->player);
            Arrow *a = &game->arrows[game->arrowCount++];
            a->pos  = game->camera.position;
            a->vel  = Vector3Scale(dir, ARROW_SPEED);
            a->life = ARROW_RANGE / ARROW_SPEED;
        }
    }

    /* ---- 右鍵 ---- */
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        /* 水桶：取水／取岩漿優先（移除流體方塊＋收入背包＋喚醒流體） */
        if (game->tool == TOOL_BUCKET && game->fluidHit) {
            BlockWorld_Set(game->world,
                           game->fluidTarget.x, game->fluidTarget.y,
                           game->fluidTarget.z, BLOCK_AIR);
            Rendering_MarkDirty(game->renderer,
                                game->fluidTarget.x, game->fluidTarget.z);
            Fluid_Notify(game->fluid, game->world,
                         game->fluidTarget.x, game->fluidTarget.y,
                         game->fluidTarget.z);
            Backpack_Add(&game->bp, (BlockID)game->fluidId);
            Audio_PlayPlace((BlockID)game->fluidId);
            return;
        }

        /* 餵食動物優先於放置方塊（比距離） */
        float mobT = 0.0f;
        int mobIdx = Mobs_Raycast(&game->mobs, game->camera.position,
                                  Player_Dir(&game->player),
                                  MC_REACH_DIST, &mobT);
        if (mobIdx >= 0 && (!game->hasHit || mobT <= game->hitDist)) {
            Mobs_Feed(&game->mobs, mobIdx);   /* 叫聲＋愛心粒子 */
            return;
        }

        /* 吃肉：手持牛肉／豬肉右鍵消耗一個並獲得跑速加成
         *（不需對準方塊；優先於放置、低於餵食） */
        if (Player_EatMeat(&game->player, &game->inv, &game->bp)) {
            Audio_PlayEat();
            return;
        }

        if (!game->hasHit) return;

        /* 工作站：右鍵開啟合成／燒煉介面（feat/craft） */
        BlockID hitId = BlockWorld_Get(game->world,
                                       game->hitBlock.x, game->hitBlock.y,
                                       game->hitBlock.z);
        if (hitId == BLOCK_CRAFTING_TABLE) {
            game->state = STATE_CRAFTING;
            return;
        }
        if (hitId == BLOCK_FURNACE) {
            game->state = STATE_FURNACE;
            return;
        }

        /* 選取格必須有方塊才能放置，且背包須有該種類存量 */
        BlockID placeId = Inv_SelectedBlock(&game->inv);
        if (placeId == BLOCK_AIR || Backpack_Count(&game->bp, placeId) <= 0)
            return;
        /* 非放置性物品（肉／羽毛等掉落物）不能放置；水可放置為源頭，由流體模擬接管流動 */
        if (!Blocks_GetDef(placeId)->placeable)
            return;

        BlockPos target = {
            game->hitBlock.x + (int)game->hitNormal.x,
            game->hitBlock.y + (int)game->hitNormal.y,
            game->hitBlock.z + (int)game->hitNormal.z,
        };
        /* 不能放進自己身體所佔的格（完整 AABB 重疊檢查） */
        if (BlockWorld_Get(game->world, target.x, target.y, target.z)
                == BLOCK_AIR &&
            !BlockOverlapsPlayer(&game->player, target)) {
            BlockWorld_Set(game->world,
                           target.x, target.y, target.z,
                           placeId);
            Rendering_MarkDirty(game->renderer, target.x, target.z);
            Fluid_Notify(game->fluid, game->world,
                         target.x, target.y, target.z);
            /* 放置消耗背包一個方塊；存量歸零時格子仍保留顯示該方塊，
             * 僅在存量為 0 時無法放置（見上方存量檢查） */
            Backpack_Consume(&game->bp, placeId);
            Audio_PlayPlace(placeId);   /* 音效（feat/audio） */
            /* 重力（fix/falling-physics）：檢查放置格本身群組 */
            Falling_Notice(game->falling, game->world,
                           target.x, target.y, target.z, true);
        }
    }
}

/* 物品欄：數字鍵 1-9 與滾輪選格 */
static void UpdateInventory(Game *game)
{
    for (int i = 0; i < INV_SLOT_COUNT; i++) {
        if (IsKeyPressed(KEY_ONE + i))   /* KEY_ONE..KEY_NINE 為連續 ASCII 值 */
            game->inv.selected = i;
    }
    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) {
        int n = INV_SLOT_COUNT;
        int sel = (game->inv.selected + (int)(wheel > 0.0f ? 1 : -1)) % n;
        if (sel < 0) sel += n;
        game->inv.selected = sel;
    }
}

/* 箭矢更新（feat/tools）：直線飛行、命中動物／固體方塊或生命耗盡消滅 */
static void UpdateArrows(Game *game, float dt)
{
    /* dt 夾限：卡頓幀的巨大 dt 會讓箭矢一幀飛出超長距離、判定錯亂 */
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.0f)  dt = 0.0f;

    for (int i = game->arrowCount - 1; i >= 0; i--) {
        Arrow *a = &game->arrows[i];
        Vector3 oldPos = a->pos;                 /* 移動前位置（命中判定用） */
        a->pos = Vector3Add(a->pos, Vector3Scale(a->vel, dt));
        a->life -= dt;

        /* 本幀飛行段：自舊位置沿速度方向的完整射線。
         * 只檢查終點會造成高速箭矢「穿牆」（終點落在牆後方），
         * 故用 Blocks_Raycast 掃過整個飛行段。 */
        Vector3 dir  = Vector3Normalize(a->vel);
        float  travel = Vector3Length(a->vel) * dt;
        bool   blockHit = false;
        float  blockT   = 1e30f;
        if (Blocks_Raycast(game->world, oldPos, dir, travel + 0.1f,
                           NULL, NULL, &blockT))
            blockHit = true;

        /* 命中動物？（自舊位置沿本幀飛行段射線，避免高速穿透；
         * 且動物必須比牆面更近才算命中——防止隔牆射擊） */
        if (a->life > 0.0f) {
            float mobT = 0.0f;
            int mob = Mobs_Raycast(&game->mobs, oldPos, dir,
                                   travel + 0.1f, &mobT);
            if (mob >= 0 && (!blockHit || mobT < blockT)) {
                Mobs_HitByArrow(&game->mobs, mob, ARROW_DMG, &game->bp);
                a->life = 0.0f;
            }
        }

        /* 命中固體方塊（動物未先命中）：箭矢釘在牆上消滅 */
        if (a->life > 0.0f && blockHit)
            a->life = 0.0f;

        /* 消滅：與最後一支交換移除（倒遍歷安全） */
        if (a->life <= 0.0f) {
            game->arrows[i] = game->arrows[game->arrowCount - 1];
            game->arrowCount--;
        }
    }
}

/* 進入遊玩狀態：清除選單期間累積的滑鼠移動量，避免視角突跳 */
static void EnterPlaying(Game *game)
{
    game->state = STATE_PLAYING;
    GetMouseDelta();
    Audio_PlayUiClick();   /* 音效（feat/audio）：選單確認反饋 */
}

/* 依狀態同步游標：PLAYING 鎖定（第一人稱視角），選單／暫停解鎖 */
static void SyncCursor(Game *game)
{
    bool want = (game->state == STATE_PLAYING);
    if (want != game->cursorCaptured) {
        game->cursorCaptured = want;
        if (want) DisableCursor();
        else      EnableCursor();
        /* 游標鎖定／解鎖時平台會 warp 游標位置，下一次 GetMouseDelta()
         * 會回報巨大的跳動量，導致視角瞬間轉向（看似「只能看到地面」）。
         * 立即 consume 掉此一次性 delta。 */
        GetMouseDelta();
    }
}

/* 墜落格變更回呼：標記對應 chunk mesh 髒汙＋喚醒附近流體。
 * ctx 為 Game（需同時取 renderer 與 fluid）。 */
static void FallingChanged(void *ctx, int x, int y, int z)
{
    Game *g = (Game *)ctx;
    Rendering_MarkDirty(g->renderer, x, z);
    Fluid_Notify(g->fluid, g->world, x, y, z);
}

static void UpdatePlaying(Game *game, float dt)
{
    /* 記錄更新前物理狀態（跳躍／落地偵測用，feat/audio） */
    bool  wasGrounded = game->player.body.grounded;
    float prevVy      = game->player.body.vel.y;

    /* 玩家：視角＋物理＋頭部搖晃（feat/player） */
    Player_Update(&game->player, game->world, dt);

    /* 音效（feat/audio）：跳躍、落地、腳步 */
    bool grounded = game->player.body.grounded;
    if (wasGrounded && !grounded && game->player.body.vel.y > 1.0f) {
        Audio_PlayJump();
    } else if (!wasGrounded && grounded && prevVy < -2.0f) {
        Audio_PlayLand(-prevVy);
    }

    float hspeed = sqrtf(game->player.body.vel.x * game->player.body.vel.x +
                         game->player.body.vel.z * game->player.body.vel.z);
    if (grounded && hspeed > 0.5f) {
        game->stepTimer += dt;
        /* 腳步間隔隨速度縮短（約 0.4~0.6 秒一步） */
        if (game->stepTimer >= 2.2f / fmaxf(hspeed, 1.0f)) {
            game->stepTimer = 0.0f;
            Audio_PlayFootstep();
        }
    } else {
        game->stepTimer = 0.0f;
    }

    /* 攝影機跟隨玩家眼睛位置與視角 */
    Vector3 dir = Player_Dir(&game->player);
    Vector3 camPos = Player_CamPos(&game->player);

    /* 受傷抖動（feat/health）：溺水／岩漿受傷時整個視角隨機抖動，
     * 幅度隨 hurtTimer 線性衰減（離開危險後平滑停止） */
    if (game->player.hurtTimer > 0.0f) {
        float k   = game->player.hurtTimer / MC_HURT_TIME;   /* 0..1 */
        float amp = MC_HURT_SHAKE_AMP * k;
        camPos.x += (GetRandomValue(-100, 100) / 100.0f) * amp;
        camPos.y += (GetRandomValue(-100, 100) / 100.0f) * amp;
        camPos.z += (GetRandomValue(-100, 100) / 100.0f) * amp;
    }

    game->camera.position = camPos;
    game->camera.target = Vector3Add(
        game->camera.position, Vector3Normalize(dir));

    /* 動物（feat/mobs）：漫遊 AI＋物理＋叫聲（玩家位置供音量衰減） */
    Mobs_Update(&game->mobs, game->world, dt, game->camera.position);

    /* 流體（feat/fluid）：水流動模擬（受方塊變動影響的水） */
    Fluid_Update(game->fluid, game->world, game->renderer);

    /* 箭矢（feat/tools）：飛行與命中判定 */
    UpdateArrows(game, dt);

    /* 物品掉落物（feat/drops）：重力落下＋漂浮＋靠近拾取 */
    UpdateDrops(game, dt);

    /* 生命（feat/health）：溺水／岩漿傷害、氧氣、自動回復；
     * 生命歸零進入死亡畫面 */
    if (UpdateHealth(game, dt)) {
        game->state = STATE_DEAD;
        game->mining = false;
        game->mineProgress = 0.0f;
    }

    UpdateSelection(game);
    UpdateBlockInteraction(game);
    UpdateInventory(game);

    /* 固體方塊墜落（fix/falling-physics）：處理本幀註冊的群組，
     * 每 0.25 秒下落 1 格；ctx 傳 game 供回呼標記渲染＋喚醒流體 */
    Falling_Update(game->falling, game->world, dt, FallingChanged, game);

    /* ESC 暫停（feat/gui：暫停選單） */
    if (IsKeyPressed(KEY_ESCAPE)) game->state = STATE_PAUSED;

    /* B 開啟背包畫面（世界暫停；feat/gui） */
    if (game->state == STATE_PLAYING && IsKeyPressed(KEY_B)) {
        game->state = STATE_BACKPACK;
        game->bpHeld = -1;
    }

    /* C 開啟合成介面（feat/craft：隨手合成，不需放置合成台；
     * 合成台配方 4 木頭→1 合成台只能在此介面取得，解決先有雞還是
     * 先有蛋的問題） */
    if (game->state == STATE_PLAYING && IsKeyPressed(KEY_C)) {
        game->state = STATE_CRAFTING;
    }
}

static void UpdateGame(Game *game, float dt)
{
    /* F11 切換全螢幕（任何狀態皆可用） */
    if (IsKeyPressed(KEY_F11)) ToggleFullscreen();

    switch (game->state) {
        case STATE_PLAYING:
            UpdatePlaying(game, dt);
            break;
        case STATE_PAUSED:
            /* ESC 繼續（feat/gui：選單按鈕於繪製階段處理） */
            if (IsKeyPressed(KEY_ESCAPE)) EnterPlaying(game);
            break;
        case STATE_BACKPACK:
            /* 背包畫面（世界暫停）：B 或 ESC 關閉並回到遊戲 */
            if (IsKeyPressed(KEY_B) || IsKeyPressed(KEY_ESCAPE)) {
                game->state = STATE_PLAYING;
                game->bpHeld = -1;   /* 丟棄目前拿起的方塊 */
            }
            break;
        case STATE_CRAFTING:
            /* C 或 ESC 關閉合成介面（feat/craft） */
            if (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_ESCAPE))
                EnterPlaying(game);
            break;
        case STATE_FURNACE:
            /* ESC 關閉熔爐介面（feat/craft） */
            if (IsKeyPressed(KEY_ESCAPE)) EnterPlaying(game);
            break;
        case STATE_DEAD:
            /* 死亡畫面（feat/health）：世界暫停；重生按鈕於繪製階段處理 */
            break;
        case STATE_MENU:
            /* 主選單 ESC 直接離開（與點「結束遊戲」相同） */
            if (IsKeyPressed(KEY_ESCAPE)) game->state = STATE_QUIT;
            break;
        case STATE_QUIT:
        default:
            break;
    }
}

/* ============================================================
 * 破壞裂痕（feat/blocks）：依破壞進度在方塊表面繪製漸增的
 * 裂痕線。
 *
 * 實作要點：
 *   - 進度分 10 個階段（0..9）：每階段多一條裂痕，既有裂痕
 *     也變長（段數隨階段增加）。
 *   - 圖樣由方塊座標＋裂痕編號雜湊決定性產生（同一方塊同一
 *     圖樣，不會抖動）。
 *   - 每條裂痕：隨機面上隨機起點，沿面切線方向隨機行走。
 *   - 色彩用中性深色半透明（alpha 隨階段遞增）：不受色彩矩陣
 *     偏移影響，混色行為可預測。
 *   - 線段沿面法線外移 0.01，避免與方塊 mesh z-fighting。
 * ============================================================ */

/* 決定性雜湊（splitmix32 變體）：同輸入必同輸出 */
static u32 CrackHash(u32 x)
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static void DrawMiningCracks(const Game *game)
{
    if (!game->mining || game->mineFrac <= 0.0f) return;

    float p = game->mineFrac;
    int stage = (int)(p * 10.0f);          /* 0..9 */
    if (stage > 9) stage = 9;

    Color crackColor = (Color){ 25, 25, 25, (u8)(70 + stage * 18) };
    Vector3 o = { (float)game->mineBlock.x,
                  (float)game->mineBlock.y,
                  (float)game->mineBlock.z };

    for (int i = 0; i <= stage; i++) {
        /* 決定性隨機源：方塊座標＋裂痕編號 */
        u32 h = CrackHash((u32)game->mineBlock.x * 1973u +
                          (u32)game->mineBlock.y * 9277u +
                          (u32)game->mineBlock.z * 26699u +
                          (u32)i * 4409u + 1u);

        /* 隨機面（0..5）與該面上隨機起點 */
        int face = (int)(h % 6u);
        float u = 0.15f + 0.7f * (float)((h >> 8) % 1000u) / 1000.0f;
        float v = 0.15f + 0.7f * (float)((h >> 18) % 1000u) / 1000.0f;

        Vector3 prev = { 0, 0, 0 };
        Vector3 nrm  = { 0, 0, 0 };
        switch (face) {
            case 0:  prev = (Vector3){ u, 0.0f, v }; nrm = (Vector3){  0, -1, 0 }; break; /* 下 */
            case 1:  prev = (Vector3){ u, 1.0f, v }; nrm = (Vector3){  0,  1, 0 }; break; /* 上 */
            case 2:  prev = (Vector3){ 0.0f, u, v }; nrm = (Vector3){ -1,  0, 0 }; break; /* -X */
            case 3:  prev = (Vector3){ 1.0f, u, v }; nrm = (Vector3){  1,  0, 0 }; break; /* +X */
            case 4:  prev = (Vector3){ u, v, 0.0f }; nrm = (Vector3){  0,  0, -1 }; break; /* -Z */
            default: prev = (Vector3){ u, v, 1.0f }; nrm = (Vector3){  0,  0,  1 }; break; /* +Z */
        }

        /* 隨機行走：2~5 段（階段高段數多），方向為面切線平面內
         * 隨機角度；沿切線方向移動使起點停留在面平面上 */
        int segs = 2 + (int)((h >> 5) % 3u) + stage / 3;
        for (int s = 0; s < segs; s++) {
            h = h * 1664525u + 1013904223u;
            float ang = (float)((h >> 6) % 1000u) / 1000.0f * 6.283185f;
            float len = 0.12f + 0.16f * (float)((h >> 14) % 1000u) / 1000.0f;

            Vector3 next = prev;
            switch (face) {
                case 0: case 1:   /* 法線 ±Y：切線平面 XZ */
                    next.x += cosf(ang) * len;
                    next.z += sinf(ang) * len;
                    break;
                case 2: case 3:   /* 法線 ±X：切線平面 YZ */
                    next.y += cosf(ang) * len;
                    next.z += sinf(ang) * len;
                    break;
                default:          /* 法線 ±Z：切線平面 XY */
                    next.x += cosf(ang) * len;
                    next.y += sinf(ang) * len;
                    break;
            }
            /* 夾在面範圍內（法線座標本已是 0 或 1，不受影響） */
            next.x = Clamp(next.x, 0.0f, 1.0f);
            next.y = Clamp(next.y, 0.0f, 1.0f);
            next.z = Clamp(next.z, 0.0f, 1.0f);

            /* 沿法線外移 0.01 避免與 mesh z-fighting */
            Vector3 a = Vector3Add(o, Vector3Add(prev, Vector3Scale(nrm, 0.01f)));
            Vector3 b = Vector3Add(o, Vector3Add(next, Vector3Scale(nrm, 0.01f)));
            DrawLine3D(a, b, crackColor);
            prev = next;
        }
    }
}

/* ============================================================
 * 繪製：狀態機分派
 * ============================================================ */

/* 掉落物繪製：小方塊（著地後以 sin 波上下漂浮） */
static void DrawDrops(const Game *game)
{
    for (int i = 0; i < game->dropCount; i++) {
        const Drop *d = &game->drops[i];
        Color c = Blocks_Color(d->item);
        float size = DROP_SIZE;

        /* 漂浮偏移：著地後以 sin 波上下浮動 */
        float bob = 0.0f;
        if (d->grounded)
            bob = DROP_BOB_AMP * sinf(d->age * DROP_BOB_HZ * 2.0f * PI);

        /* 岩漿燃燒（feat/health）：隨燃燒進度縮小並朝橘紅過渡 */
        if (d->burnTimer > 0.0f) {
            float p = 1.0f - d->burnTimer / DROP_BURN_TIME;   /* 0..1 */
            size = DROP_SIZE * (1.0f - 0.6f * p);             /* 逐漸縮小 */
            const Color burn = { 255, 110, 20, 255 };         /* 目標橘紅 */
            c.r = (unsigned char)(c.r + (burn.r - c.r) * p);
            c.g = (unsigned char)(c.g + (burn.g - c.g) * p);
            c.b = (unsigned char)(c.b + (burn.b - c.b) * p);
        }

        Vector3 pos = d->pos;
        pos.y += bob;

        DrawCube(pos, size, size, size, c);
    }
}

static void DrawPlaying(const Game *game)
{
    /* 重建髒 chunk（方塊變動後）再繪製 */
    Rendering_Update(game->renderer, game->world);

    BeginMode3D(game->camera);

        Rendering_Draw(game->renderer);

        /* 動物（feat/mobs）：身體＋頭部＋愛心粒子 */
        Mobs_Draw(&game->mobs);

        /* 物品掉落物（feat/drops）：漂浮小方塊 */
        DrawDrops(game);

        /* 箭矢（feat/tools）：短線段表示飛行中的箭 */
        for (int i = 0; i < game->arrowCount; i++) {
            const Arrow *a = &game->arrows[i];
            Vector3 tail = Vector3Subtract(
                a->pos, Vector3Scale(Vector3Normalize(a->vel), 0.35f));
            DrawLine3D(tail, a->pos, (Color){ 90, 70, 50, 255 });
        }

        /* 選取目標高亮 */
        if (game->hasHit) {
            DrawCubeWires((Vector3){ game->hitBlock.x + 0.5f,
                                     game->hitBlock.y + 0.5f,
                                     game->hitBlock.z + 0.5f },
                          MC_BLOCK_SIZE * 1.02f, MC_BLOCK_SIZE * 1.02f,
                          MC_BLOCK_SIZE * 1.02f, YELLOW);
        }

        /* 破壞裂痕疊加（依進度階段） */
        DrawMiningCracks(game);

    EndMode3D();
}

/* 繪製 HUD（feat/gui） */
static void DrawHudOverlay(const Game *game)
{
    /* 受傷紅色暗角（feat/health）：溺水／岩漿受傷時畫面邊緣輕微泛紅，
     * 強度隨 hurtTimer 衰減；刻意保持清淡，避免搶走畫面注意力。
     * 繪於 HUD 之前，使心形／快捷列等介面保持清晰。 */
    if (game->player.hurtTimer > 0.0f) {
        float k = game->player.hurtTimer / MC_HURT_TIME;   /* 0..1 */
        const int sw = GetScreenWidth();
        const int sh = GetScreenHeight();

        /* 全畫面極輕紅染 */
        DrawRectangle(0, 0, sw, sh,
                      (Color){ 190, 10, 10, (unsigned char)(14.0f * k) });

        /* 邊緣漸層暗角：兩層由外（厚、強）往內（薄、弱）疊加出漸層 */
        const int maxTh = sh / 8;
        for (int i = 0; i < 2; i++) {
            float f = (float)i / 2.0f;                  /* 0 → 0.5 */
            int th = maxTh - (int)(maxTh * f);          /* 厚度遞減 */
            if (th < 1) th = 1;
            int a = (int)((8.0f + 22.0f * f) * k);      /* 越外層越強 */
            Color c = { 175, 0, 0, (unsigned char)a };
            DrawRectangle(0, 0, sw, th, c);             /* 上緣 */
            DrawRectangle(0, sh - th, sw, th, c);       /* 下緣 */
            DrawRectangle(0, 0, th, sh, c);             /* 左緣 */
            DrawRectangle(sw - th, 0, th, sh, c);       /* 右緣 */
        }
    }

    const GuiHudData hud = {
        .inv    = &game->inv,
        .bp     = &game->bp,
        .player = &game->player,
        .fps    = GetFPS(),
        /* 破壞進度 0..1；-1 表示未在破壞（HUD 不顯示時間條） */
        .mineProgress = game->mining ? game->mineFrac : -1.0f,
        .tool   = game->tool,
    };
    Gui_DrawHud(&hud);
}

static void DrawGame(Game *game)
{
    switch (game->state) {
        case STATE_PLAYING:
            DrawPlaying(game);
            DrawHudOverlay(game);
            break;
        case STATE_PAUSED: {
            DrawPlaying(game);
            DrawHudOverlay(game);
            /* 暫停選單（feat/gui）：按鈕點擊於此幀處理 */
            GuiMenuResult r = Gui_DrawPauseMenu();
            switch (r) {
                case GUI_MENU_CONTINUE:
                    EnterPlaying(game);
                    break;
                case GUI_MENU_SAVE_QUIT:
                    game->state = STATE_QUIT; /* 離開時自動存檔 */
                    break;
                case GUI_MENU_QUIT:
                    game->noSave = true;
                    game->state = STATE_QUIT;
                    break;
                default:
                    break;
            }
            break;
        }
        case STATE_BACKPACK:
            DrawPlaying(game);
            DrawHudOverlay(game);
            /* 背包畫面（feat/gui）：點擊拿起／指派於此幀處理 */
            Gui_DrawBackpack(&game->bp, &game->inv, &game->bpHeld);
            break;
        case STATE_CRAFTING: {
            DrawPlaying(game);
            DrawHudOverlay(game);
            /* 合成介面（feat/craft）：點擊列後執行合成 */
            int clicked = Gui_DrawCrafting(&game->bp);
            if (clicked >= 0) Craft_TryCraft(&game->bp, clicked);
            break;
        }
        case STATE_FURNACE: {
            DrawPlaying(game);
            DrawHudOverlay(game);
            /* 熔爐介面（feat/craft）：點擊列後執行燒煉 */
            int clicked = Gui_DrawFurnace(&game->bp);
            if (clicked >= 0) Smelt_TrySmelt(&game->bp, clicked);
            break;
        }
        case STATE_DEAD:
            DrawPlaying(game);
            /* 死亡畫面（feat/health）：點擊 RESPAWN 回到出生點 */
            if (Gui_DrawDeathScreen()) {
                RespawnPlayer(game);
                game->state = STATE_PLAYING;
            }
            break;
        case STATE_MENU: {
            DrawPlaying(game);
            /* 主選單（feat/gui） */
            GuiMenuResult r = Gui_DrawMainMenu();
            if (r == GUI_MENU_CONTINUE)
                EnterPlaying(game);
            else if (r == GUI_MENU_QUIT)
                game->state = STATE_QUIT;
            break;
        }
        case STATE_QUIT:
        default:
            break;
    }
}

/* ============================================================
 * 主迴圈進入點（core.h 對外介面）
 * ============================================================ */
void Core_Run(void)
{
    Game game;
    if (!InitGame(&game)) {
        /* 初始化失敗（記憶體不足）：視窗已建立但子系統不全，關閉視窗後退出 */
        CloseWindow();
        return;
    }

    while (!WindowShouldClose() && game.state != STATE_QUIT) {
        float dt = GetFrameTime();

        UpdateGame(&game, dt);

        BeginDrawing();
            ClearBackground((Color){ 135, 190, 255, 255 }); /* 天空藍 */
            DrawGame(&game);
        EndDrawing();

        SyncCursor(&game);
    }

    /* 關閉視窗／選單離開：自動存檔；「不存檔離開」除外 */
    ShutdownGame(&game, !game.noSave);
}