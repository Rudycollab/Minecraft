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
 * HUD／快捷列／準星由 feat/gui 接手。
 * 地形生成已接入（worldgen.c，feat/world-gen）；
 * chunk mesh 繪製已接入（rendering.c，feat/rendering）。
 * 存檔／讀檔已接入（save.c，feat/save-load）：啟動時自動載入、
 * 離開時自動儲存。
 */
#include "core.h"
#include "Minecraft.h"
#include "blocks.h"
#include "worldgen.h"
#include "rendering.h"
#include "player.h"
#include "save.h"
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
    bool        hasHit;        /* 是否正選取到方塊 */
    BlockPos    hitBlock;      /* 選取中方塊座標 */
    Vector3     hitNormal;     /* 選取方塊被進入的面（放置往外推用） */
} Game;

/* ============================================================
 * 初始化 / 清理
 * ============================================================ */
static void InitGame(Game *game)
{
    InitWindow(MC_SCREEN_WIDTH, MC_SCREEN_HEIGHT, MC_NAME);
    SetTargetFPS(MC_TARGET_FPS);

    game->state = STATE_PLAYING;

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

static void ShutdownGame(Game *game)
{
    /* 自動存檔（feat/save-load）：正常離開（ESC／關閉視窗）前儲存 */
    if (Save_Game(SAVE_FILE, game->world, &game->player, &game->inv))
        TraceLog(LOG_INFO, "已儲存：%s", SAVE_FILE);
    else
        TraceLog(LOG_WARNING, "存檔失敗：%s", SAVE_FILE);

    Rendering_Destroy(game->renderer);
    BlockWorld_Destroy(game->world);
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
            BlockWorld_Set(game->world,
                           target.x, target.y, target.z,
                           Inv_SelectedBlock(&game->inv));
            Rendering_MarkDirty(game->renderer, target.x, target.z);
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

static void UpdatePlaying(Game *game, float dt)
{
    /* 玩家：視角＋物理＋頭部搖晃（feat/player） */
    Player_Update(&game->player, game->world, dt);

    /* 攝影機跟隨玩家眼睛位置與視角 */
    Vector3 dir = Player_Dir(&game->player);
    game->camera.position = Player_CamPos(&game->player);
    game->camera.target = Vector3Add(
        game->camera.position, Vector3Normalize(dir));

    UpdateSelection(game);
    UpdateBlockInteraction(game);
    UpdateInventory(game);

    /* ESC 離開 */
    if (IsKeyPressed(KEY_ESCAPE)) game->state = STATE_QUIT;
}

static void UpdateGame(Game *game, float dt)
{
    switch (game->state) {
        case STATE_PLAYING:
            UpdatePlaying(game, dt);
            break;
        case STATE_PAUSED:
            /* feat/gui：這裡實作暫停選單互動 */
            break;
        case STATE_MENU:
        case STATE_QUIT:
        default:
            break;
    }
}

/* ============================================================
 * 繪製：狀態機分派
 * ============================================================ */

/* 【暫置】HUD：快捷列＋狀態列＋十字準星（feat/gui 接手） */
static void DrawHud(const Game *game)
{
    /* 快捷列 */
    const int slotSize = 44;
    const int gap      = 4;
    const int totalW   = INV_SLOT_COUNT * slotSize + (INV_SLOT_COUNT - 1) * gap;
    /* 以實際螢幕尺寸繪製，修正全螢幕／最大化時 HUD 偏移 */
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();
    const int startX   = (sw - totalW) / 2;
    const int barY     = sh - slotSize - 14;

    for (int i = 0; i < INV_SLOT_COUNT; i++) {
        int x = startX + i * (slotSize + gap);
        DrawRectangle(x, barY, slotSize, slotSize, (Color){ 0, 0, 0, 150 });
        DrawRectangle(x + 6, barY + 6, slotSize - 12, slotSize - 12,
                      Blocks_Color(game->inv.slots[i]));
        DrawText(TextFormat("%d", i + 1), x + 3, barY + 2, 12,
                 (Color){ 220, 220, 220, 255 });
        if (i == game->inv.selected)
            DrawRectangleLines(x - 2, barY - 2, slotSize + 4, slotSize + 4,
                               YELLOW);
    }

    /* 目前選取方塊名稱 */
    DrawText(Blocks_Name(Inv_SelectedBlock(&game->inv)),
             startX, barY - 24, 16, RAYWHITE);

    /* 狀態列 */
    DrawRectangle(0, 0, sw, 26, (Color){ 0, 0, 0, 140 });
    DrawText(TextFormat("%s v%s  |  FPS: %d  |  WASD:移動  Shift:疾跑  Space:跳躍  左鍵:破壞  右鍵:放置  1-9/滾輪:選方塊  Alt按住:暫停視角  ESC:離開",
                        MC_NAME, MC_VERSION, GetFPS()),
             8, 5, 16, RAYWHITE);

    /* 十字準星 */
    DrawLine(sw / 2 - 8, sh / 2, sw / 2 + 8, sh / 2, WHITE);
    DrawLine(sw / 2, sh / 2 - 8, sw / 2, sh / 2 + 8, WHITE);
}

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

    DrawHud(game);
}

static void DrawGame(const Game *game)
{
    switch (game->state) {
        case STATE_PLAYING:
            DrawPlaying(game);
            break;
        case STATE_PAUSED:
            DrawPlaying(game);
            /* feat/gui：這裡畫暫停覆蓋層 */
            break;
        case STATE_MENU:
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
    }

    ShutdownGame(&game);
}