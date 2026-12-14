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
 * HUD／快捷列／準星、主選單與暫停選單在 gui.c（feat/gui）；
 * 啟動後先進主選單，ESC 於遊戲中切換暫停選單。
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
#include "raylib.h"
#include "raymath.h"
#include <math.h>
#include <stdio.h>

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
} Game;

/* ============================================================
 * 初始化 / 清理
 * ============================================================ */
static void InitGame(Game *game)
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

    game->world = BlockWorld_Create();
    game->fluid = Fluid_Create();
    /* 地形生成（feat/world-gen）：初始載入 9x9 chunk（半徑 MC_WORLD_RADIUS） */
    WorldGen_Generate(game->world, -MC_WORLD_RADIUS, MC_WORLD_RADIUS,
                      -MC_WORLD_RADIUS, MC_WORLD_RADIUS);

    /* 存檔讀取（feat/save-load）：有存檔檔還原玩家／物品欄／方塊差異；
     * 失敗（無檔案或損毀）時重生成地形還原全新世界，再走預設初始化 */
    if (Load_Game(SAVE_FILE, game->world, &game->player, &game->inv)) {
        TraceLog(LOG_INFO, "已載入存檔：%s", SAVE_FILE);
    } else {
        WorldGen_Generate(game->world, -MC_WORLD_RADIUS, MC_WORLD_RADIUS,
                          -MC_WORLD_RADIUS, MC_WORLD_RADIUS); /* 清除可能的部分載入痕跡 */
        Inv_Init(&game->inv);
        /* 玩家（feat/player）：自高處生成，靠重力落地 */
        Player_Init(&game->player, 8.0f, 24.0f, 8.0f, 0.0f, -25.0f);
    }

    /* 動物生成（feat/mobs）：世界定案後於地表隨機生成；不存檔，
     * 每次啟動重新生成 */
    Mobs_Init(&game->mobs, game->world);

    /* 固體方塊墜落（fix/falling-physics）：事件觸發，世界生成後
     * 不掃描（天然地形不會自體崩塌） */
    game->falling = Falling_Create();

    /* chunk mesh 渲染（feat/rendering）：世界資料定案後重建全部 */
    game->renderer = Rendering_Create();
    Rendering_RebuildAll(game->renderer, game->world);

    game->camera = (Camera3D){
        .position = Player_CamPos(&game->player),
        .target   = (Vector3){ 0.0f, 8.0f, 0.0f },
        .up       = (Vector3){ 0.0f, 1.0f, 0.0f },
        .fovy     = 70.0f,
        .projection = CAMERA_PERSPECTIVE,
    };
}

static void ShutdownGame(Game *game, bool doSave)
{
    /* 存檔（feat/save-load）：離開時儲存；
     * 暫停選單「不存檔離開」時跳過，其餘（關閉視窗／選單離開）皆存 */
    if (doSave) {
        if (Save_Game(SAVE_FILE, game->world, &game->player, &game->inv))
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

/* 選取目標更新：自攝影機沿視角做 DDA 射線投射 */
static void UpdateSelection(Game *game)
{
    Vector3 dir = Player_Dir(&game->player);
    game->hasHit = Blocks_Raycast(game->world, game->camera.position, dir,
                                  MC_REACH_DIST, &game->hitBlock,
                                  &game->hitNormal, &game->hitDist);
}

/* 重設破壞進度（放開／換目標／破壞完成時） */
static void ResetMining(Game *game)
{
    game->mining = false;
    game->mineProgress = 0.0f;
    game->mineFrac = 0.0f;
}

/* 左鍵持續破壞（依方塊硬度累積進度）、右鍵放置／餵食動物 */
static void UpdateBlockInteraction(Game *game)
{
    /* ---- 左鍵：按住持續破壞，進度依 hardness 累積 ---- */
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        /* 放開：重設進度（裂痕消失） */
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
            game->mineProgress += GetFrameTime();
            game->mineFrac = game->mineProgress / def->hardness;
            if (game->mineFrac > 1.0f) game->mineFrac = 1.0f;

            if (game->mineProgress >= def->hardness) {
                /* 破壞完成：移除方塊＋收入物品欄＋音效，重設進度 */
                BlockWorld_Set(game->world,
                               game->hitBlock.x, game->hitBlock.y,
                               game->hitBlock.z, BLOCK_AIR);
                Rendering_MarkDirty(game->renderer,
                                    game->hitBlock.x, game->hitBlock.z);
                Fluid_Notify(game->fluid, game->world,
                             game->hitBlock.x, game->hitBlock.y, game->hitBlock.z);
                Inv_AddBlock(&game->inv, id);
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

    /* ---- 右鍵：餵食動物優先於放置方塊（比距離） ---- */
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        float mobT = 0.0f;
        int mobIdx = Mobs_Raycast(&game->mobs, game->camera.position,
                                  Player_Dir(&game->player),
                                  MC_REACH_DIST, &mobT);
        if (mobIdx >= 0 && (!game->hasHit || mobT <= game->hitDist)) {
            Mobs_Feed(&game->mobs, mobIdx);   /* 叫聲＋愛心粒子 */
            return;
        }

        if (!game->hasHit) return;

        /* 選取格必須有方塊才能放置（物品欄初始為空，需先破壞收集） */
        BlockID placeId = Inv_SelectedBlock(&game->inv);
        if (placeId == BLOCK_AIR || Inv_SelectedCount(&game->inv) <= 0)
            return;

        BlockPos target = {
            game->hitBlock.x + (int)game->hitNormal.x,
            game->hitBlock.y + (int)game->hitNormal.y,
            game->hitBlock.z + (int)game->hitNormal.z,
        };
        /* 不能放進自己所在的格 */
        BlockPos camCell = {
            (int)floorf(game->camera.position.x),
            (int)floorf(game->camera.position.y),
            (int)floorf(game->camera.position.z),
        };
        if (BlockWorld_Get(game->world, target.x, target.y, target.z)
                == BLOCK_AIR &&
            !(target.x == camCell.x && target.y == camCell.y &&
              target.z == camCell.z)) {
            BlockWorld_Set(game->world,
                           target.x, target.y, target.z,
                           placeId);
            Rendering_MarkDirty(game->renderer, target.x, target.z);
            Fluid_Notify(game->fluid, game->world,
                         target.x, target.y, target.z);
            Inv_ConsumeSelected(&game->inv);   /* 放置消耗一個方塊 */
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
    }
}

/* 墜落格變更回呼：標記對應 chunk mesh 髒汙（feat/rendering） */
static void FallingChanged(void *ctx, int x, int y, int z)
{
    (void)y;
    Rendering_MarkDirty((Rendering *)ctx, x, z);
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
    game->camera.position = Player_CamPos(&game->player);
    game->camera.target = Vector3Add(
        game->camera.position, Vector3Normalize(dir));

    /* 動物（feat/mobs）：漫遊 AI＋物理＋叫聲（玩家位置供音量衰減） */
    Mobs_Update(&game->mobs, game->world, dt, game->camera.position);

    /* 流體（feat/fluid）：水流動模擬（受方塊變動影響的水） */
    Fluid_Update(game->fluid, game->world, game->renderer);

    UpdateSelection(game);
    UpdateBlockInteraction(game);
    UpdateInventory(game);

    /* 固體方塊墜落（fix/falling-physics）：處理本幀註冊的群組，
     * 每 0.25 秒下落 1 格 */
    Falling_Update(game->falling, game->world, dt, FallingChanged,
                   game->renderer);

    /* ESC 暫停（feat/gui：暫停選單） */
    if (IsKeyPressed(KEY_ESCAPE)) game->state = STATE_PAUSED;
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

static void DrawPlaying(const Game *game)
{
    /* 重建髒 chunk（方塊變動後）再繪製 */
    Rendering_Update(game->renderer, game->world);

    BeginMode3D(game->camera);

        Rendering_Draw(game->renderer);

        /* 動物（feat/mobs）：身體＋頭部＋愛心粒子 */
        Mobs_Draw(&game->mobs);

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
    const GuiHudData hud = {
        .inv    = &game->inv,
        .player = &game->player,
        .fps    = GetFPS(),
        /* 破壞進度 0..1；-1 表示未在破壞（HUD 不顯示時間條） */
        .mineProgress = game->mining ? game->mineFrac : -1.0f,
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
    InitGame(&game);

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