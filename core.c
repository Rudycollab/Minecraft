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
 * 流體擴散已接入（fluids.c，fix/block-interaction）：玩家放置的水
 * 每 5 秒向四個水平方向各擴散一格（無距離上限）、岩漿每 7 秒
 * （最多 3 格）；流體與非基岩固體在下方無支撐時向下墜落。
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
#include "fluids.h"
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
    Fluids     *fluids;        /* 流體擴散（fix/block-interaction） */
    Falling    *falling;       /* 固體方塊墜落（fix/block-interaction） */
    Inventory   inv;           /* 物品欄快捷列（feat/blocks） */
    bool        hasHit;        /* 是否正選取到方塊 */
    BlockPos    hitBlock;      /* 選取中方塊座標 */
    Vector3     hitNormal;     /* 選取方塊被進入的面（放置往外推用） */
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

    game->world = BlockWorld_Create();
    /* 地形生成（feat/world-gen）：初始載入 3x3 chunk */
    WorldGen_Generate(game->world, -1, 1, -1, 1);

    /* 存檔讀取（feat/save-load）：有存檔檔還原玩家／物品欄／方塊差異；
     * 失敗（無檔案或損毀）時重生成地形還原全新世界，再走預設初始化 */
    if (Load_Game(SAVE_FILE, game->world, &game->player, &game->inv)) {
        TraceLog(LOG_INFO, "已載入存檔：%s", SAVE_FILE);
    } else {
        WorldGen_Generate(game->world, -1, 1, -1, 1); /* 清除可能的部分載入痕跡 */
        Inv_Init(&game->inv);
        /* 玩家（feat/player）：自高處生成，靠重力落地 */
        Player_Init(&game->player, 8.0f, 24.0f, 8.0f, 0.0f, -25.0f);
    }

    /* 流體擴散（fix/block-interaction）：世界資料定案後掃描，
     * 註冊玩家放置的流體為源（自然地形海水不擴散） */
    game->fluids = Fluids_Create();
    Fluids_ScanWorld(game->fluids, game->world);

    /* 固體方塊墜落（fix/block-interaction）：事件觸發，世界生成
     * 後不掃描（天然地形不自體崩塌） */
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
    Falling_Destroy(game->falling);
    Fluids_Destroy(game->fluids);
    Rendering_Destroy(game->renderer);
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
                                  &game->hitNormal);
}

/* 左鍵破壞、右鍵放置（皆作用於目前選取目標） */
static void UpdateBlockInteraction(Game *game)
{
    if (!game->hasHit) return;

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        u8 id = BlockWorld_Get(game->world,
                               game->hitBlock.x, game->hitBlock.y,
                               game->hitBlock.z);
        if (!Blocks_GetDef(id)->indestructible) {
            BlockWorld_Set(game->world,
                           game->hitBlock.x, game->hitBlock.y,
                           game->hitBlock.z, BLOCK_AIR);
            Rendering_MarkDirty(game->renderer,
                                game->hitBlock.x, game->hitBlock.z);
            Audio_PlayBreak(id);   /* 音效（feat/audio） */
            /* 重力（fix/block-interaction）：掃描被挖格上方直列 */
            Falling_Notice(game->falling, game->world,
                           game->hitBlock.x, game->hitBlock.y,
                           game->hitBlock.z, false);
        }
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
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
            BlockID placeId = Inv_SelectedBlock(&game->inv);
            if (placeId == BLOCK_AIR) return;   /* 空槽不放置任何方塊 */
            BlockWorld_Set(game->world,
                           target.x, target.y, target.z,
                           placeId);
            Rendering_MarkDirty(game->renderer, target.x, target.z);
            Audio_PlayPlace(placeId);   /* 音效（feat/audio） */
            /* 玩家放置的流體登記為擴散源（fix/block-interaction） */
            Fluids_RegisterSource(game->fluids,
                                  target.x, target.y, target.z, placeId);
            /* 重力（fix/block-interaction）：檢查放置格本身 */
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

/* 流體擴散變更回呼：標記對應 chunk mesh 髒汙（feat/rendering） */
static void FluidsChanged(void *ctx, int x, int y, int z)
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

    UpdateSelection(game);
    UpdateBlockInteraction(game);
    UpdateInventory(game);

    /* 流體擴散（fix/block-interaction）：水 5s／岩漿 7s 各一步；
     * 流體與固體各自計時下落 */
    Fluids_Update(game->fluids, game->world, dt, FluidsChanged,
                  game->renderer);
    Falling_Update(game->falling, game->world, dt, FluidsChanged,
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
 * 繪製：狀態機分派
 * ============================================================ */

static void DrawPlaying(const Game *game)
{
    /* 重建髒 chunk（方塊變動後）再繪製 */
    Rendering_Update(game->renderer, game->world);

    BeginMode3D(game->camera);

        Rendering_Draw(game->renderer);

        /* 選取目標高亮 */
        if (game->hasHit) {
            DrawCubeWires((Vector3){ game->hitBlock.x + 0.5f,
                                     game->hitBlock.y + 0.5f,
                                     game->hitBlock.z + 0.5f },
                          MC_BLOCK_SIZE * 1.02f, MC_BLOCK_SIZE * 1.02f,
                          MC_BLOCK_SIZE * 1.02f, YELLOW);
        }

    EndMode3D();
}

/* 繪製 HUD（feat/gui） */
static void DrawHudOverlay(const Game *game)
{
    const GuiHudData hud = {
        .inv    = &game->inv,
        .player = &game->player,
        .fps    = GetFPS(),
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