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
 * 註：除錯攝影機（WASD＋滑鼠視角）、測試世界與繪製屬「暫置」內容，
 * 之後由對應分支接手：
 *   - 除錯攝影機／視角控制 -> feat/player
 *   - 測試世界生成         -> feat/world-gen
 *   - chunk mesh 繪製      -> feat/rendering
 *   - HUD／快捷列／準星    -> feat/gui
 */
#include "core.h"
#include "Minecraft.h"
#include "blocks.h"
#include "raylib.h"
#include "raymath.h"
#include <math.h>

/* ============================================================
 * 遊戲狀態（之後各子系統將嵌入此結構）
 * ============================================================ */
typedef struct Game {
    GameState   state;
    bool        debugCam;      /* 【暫置】除錯自由飛行攝影機，feat/player 接手 */
    Camera3D    camera;
    float       yaw;
    float       pitch;
    BlockWorld *world;         /* 方塊世界儲存（feat/blocks） */
    Inventory   inv;           /* 物品欄快捷列（feat/blocks） */
    bool        hasHit;        /* 是否正選取到方塊 */
    BlockPos    hitBlock;      /* 選取中方塊座標 */
    Vector3     hitNormal;     /* 選取方塊被進入的面（放置往外推用） */
} Game;

/* ============================================================
 * 【暫置】測試世界：草原＋泥土／石頭層＋幾棵樹
 * （feat/world-gen 將以正式地形生成取代）
 * ============================================================ */
#define TEST_CHUNK_MIN (-1)
#define TEST_CHUNK_MAX (1)

static void PlaceTree(BlockWorld *world, int x, int z)
{
    for (int y = 7; y <= 9; y++)
        BlockWorld_Set(world, x, y, z, BLOCK_WOOD);
    for (int dy = 9; dy <= 10; dy++)
        for (int dx = -2; dx <= 2; dx++)
            for (int dz = -2; dz <= 2; dz++) {
                if ((dx == 2 || dx == -2) && (dz == 2 || dz == -2)) continue;
                if (dy == 9 && dx == 0 && dz == 0) continue; /* 樹幹位置 */
                BlockWorld_Set(world, x + dx, dy, z + dz, BLOCK_LEAVES);
            }
}

static void GenerateTestWorld(BlockWorld *world)
{
    for (int cx = TEST_CHUNK_MIN; cx <= TEST_CHUNK_MAX; cx++) {
        for (int cz = TEST_CHUNK_MIN; cz <= TEST_CHUNK_MAX; cz++) {
            for (int lz = 0; lz < MC_CHUNK_SIZE; lz++) {
                for (int lx = 0; lx < MC_CHUNK_SIZE; lx++) {
                    int x = cx * MC_CHUNK_SIZE + lx;
                    int z = cz * MC_CHUNK_SIZE + lz;
                    BlockWorld_Set(world, x, 0, z, BLOCK_BEDROCK);
                    for (int y = 1; y <= 3; y++)
                        BlockWorld_Set(world, x, y, z, BLOCK_STONE);
                    BlockWorld_Set(world, x, 4, z, BLOCK_DIRT);
                    BlockWorld_Set(world, x, 5, z, BLOCK_DIRT);
                    BlockWorld_Set(world, x, 6, z, BLOCK_GRASS);
                }
            }
        }
    }
    PlaceTree(world,  4,  4);
    PlaceTree(world, -8,  2);
    PlaceTree(world,  2, -9);
}

/* ============================================================
 * 初始化 / 清理
 * ============================================================ */
static void InitGame(Game *game)
{
    InitWindow(MC_SCREEN_WIDTH, MC_SCREEN_HEIGHT, MC_NAME);
    SetTargetFPS(MC_TARGET_FPS);

    game->state    = STATE_PLAYING;
    game->debugCam = true;
    game->yaw      = 0.0f;
    game->pitch    = -25.0f;

    game->world = BlockWorld_Create();
    GenerateTestWorld(game->world);
    Inv_Init(&game->inv);

    game->camera = (Camera3D){
        .position = (Vector3){ 8.0f, 10.0f, 8.0f },
        .target   = (Vector3){ 0.0f, 6.0f, 0.0f },
        .up       = (Vector3){ 0.0f, 1.0f, 0.0f },
        .fovy     = 70.0f,
        .projection = CAMERA_PERSPECTIVE,
    };
}

static void ShutdownGame(Game *game)
{
    BlockWorld_Destroy(game->world);
    CloseWindow();
}

/* ============================================================
 * 更新：狀態機分派
 * ============================================================ */

/* 視角方向向量（yaw/pitch -> 單位向量） */
static Vector3 CameraDir(const Game *game)
{
    return (Vector3){
        .x = cosf(game->pitch * DEG2RAD) * sinf(game->yaw * DEG2RAD),
        .y = sinf(game->pitch * DEG2RAD),
        .z = cosf(game->pitch * DEG2RAD) * cosf(game->yaw * DEG2RAD),
    };
}

/* 【暫置】除錯用自由飛行攝影機（WASD＋滑鼠），feat/player 接手 */
static void UpdateDebugCamera(Game *game)
{
    /* 滑鼠控制視角（向右移→視角向右，向上移→視角向上）。
     * 用位移增量 GetMouseDelta()：穩定、不自轉、yaw＋pitch 都正常。
     * 按住 Alt 時凍結視角，讓游標可自由移動（重新定位或操作 UI）；
     * 放開 Alt 恢復。放開的那一幀跳過更新，避免游標移動量一次套入造成跳動。
     * （右鍵已保留給「放置方塊」，feat/blocks。） */
    static bool prevAlt = false;
    bool alt = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    bool altReleased = prevAlt && !alt;   /* 放開的轉換幀 */
    prevAlt = alt;

    if (!alt && !altReleased) {
        Vector2 mouse = GetMouseDelta();
        game->yaw   -= mouse.x * 0.15f;
        game->pitch -= mouse.y * 0.15f;
        if (game->pitch >  89.0f) game->pitch =  89.0f;
        if (game->pitch < -89.0f) game->pitch = -89.0f;
    }

    Vector3 dir = CameraDir(game);
    Vector3 right = Vector3Normalize(Vector3CrossProduct(dir, game->camera.up));

    float speed = MC_WALK_SPEED * 4.0f; /* 除錯用加速 */
    if (IsKeyDown(KEY_LEFT_SHIFT)) speed *= 2.0f;

    Vector3 move = { 0 };
    if (IsKeyDown(KEY_W)) move = Vector3Add(move, dir);
    if (IsKeyDown(KEY_S)) move = Vector3Subtract(move, dir);
    if (IsKeyDown(KEY_A)) move = Vector3Add(move, Vector3Scale(right, -1.0f));
    if (IsKeyDown(KEY_D)) move = Vector3Add(move, right);
    if (IsKeyDown(KEY_SPACE)) move = Vector3Add(move, game->camera.up);
    if (IsKeyDown(KEY_LEFT_CONTROL)) move = Vector3Subtract(move, game->camera.up);

    game->camera.position = Vector3Add(
        game->camera.position, Vector3Scale(move, speed * GetFrameTime()));
    game->camera.target = Vector3Add(
        game->camera.position, Vector3Normalize(dir));
}

/* 選取目標更新：自攝影機沿視角做 DDA 射線投射 */
static void UpdateSelection(Game *game)
{
    Vector3 dir = CameraDir(game);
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
    (void)dt; /* TODO: 之後掛物理、世界模擬等子系統 */

    if (game->debugCam) {
        UpdateDebugCamera(game);
    }
    UpdateSelection(game);
    UpdateBlockInteraction(game);
    UpdateInventory(game);

    /* ESC 離開 */
    if (IsKeyPressed(KEY_ESCAPE)) game->state = STATE_QUIT;
    /* F 切換除錯攝影機 */
    if (IsKeyPressed(KEY_F))      game->debugCam = !game->debugCam;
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

/* 相鄰面是否外露： Neighbor 為 AIR，或為「不同 id」的透明方塊 */
static bool FaceExposed(u8 self, u8 neighbor)
{
    if (neighbor == BLOCK_AIR) return true;
    return Blocks_GetDef(neighbor)->transparent && neighbor != self;
}

/* 【暫置】繪製外露方塊（feat/rendering 將以 chunk mesh 取代） */
static void DrawWorld(const BlockWorld *world)
{
    int count = BlockWorld_ChunkCount(world);
    for (int ci = 0; ci < count; ci++) {
        int cx, cz;
        BlockWorld_ChunkCoord(world, ci, &cx, &cz);
        const Chunk *chunk = BlockWorld_Chunk(world, ci);

        for (int y = 0; y < MC_CHUNK_HEIGHT; y++) {
            for (int lz = 0; lz < MC_CHUNK_SIZE; lz++) {
                for (int lx = 0; lx < MC_CHUNK_SIZE; lx++) {
                    u8 id = Chunk_Get(chunk, lx, y, lz);
                    if (id == BLOCK_AIR) continue;

                    int x = cx * MC_CHUNK_SIZE + lx;
                    int z = cz * MC_CHUNK_SIZE + lz;

                    bool exposed =
                        FaceExposed(id, BlockWorld_Get(world, x, y + 1, z)) ||
                        FaceExposed(id, BlockWorld_Get(world, x, y - 1, z)) ||
                        FaceExposed(id, BlockWorld_Get(world, x + 1, y, z)) ||
                        FaceExposed(id, BlockWorld_Get(world, x - 1, y, z)) ||
                        FaceExposed(id, BlockWorld_Get(world, x, y, z + 1)) ||
                        FaceExposed(id, BlockWorld_Get(world, x, y, z - 1));
                    if (!exposed) continue;

                    DrawCube((Vector3){ x + 0.5f, y + 0.5f, z + 0.5f },
                             MC_BLOCK_SIZE, MC_BLOCK_SIZE, MC_BLOCK_SIZE,
                             Blocks_Color(id));
                }
            }
        }
    }
}

/* 【暫置】HUD：快捷列＋狀態列＋十字準星（feat/gui 接手） */
static void DrawHud(const Game *game)
{
    /* 快捷列 */
    const int slotSize = 44;
    const int gap      = 4;
    const int totalW   = INV_SLOT_COUNT * slotSize + (INV_SLOT_COUNT - 1) * gap;
    const int startX   = (MC_SCREEN_WIDTH - totalW) / 2;
    const int barY     = MC_SCREEN_HEIGHT - slotSize - 14;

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
    DrawRectangle(0, 0, MC_SCREEN_WIDTH, 26, (Color){ 0, 0, 0, 140 });
    DrawText(TextFormat("%s v%s  |  FPS: %d  |  左鍵:破壞  右鍵:放置  1-9/滾輪:選方塊  Alt按住:暫停視角  ESC:離開",
                        MC_NAME, MC_VERSION, GetFPS()),
             8, 5, 16, RAYWHITE);

    /* 十字準星 */
    DrawLine(MC_SCREEN_WIDTH / 2 - 8, MC_SCREEN_HEIGHT / 2,
             MC_SCREEN_WIDTH / 2 + 8, MC_SCREEN_HEIGHT / 2, WHITE);
    DrawLine(MC_SCREEN_WIDTH / 2, MC_SCREEN_HEIGHT / 2 - 8,
             MC_SCREEN_WIDTH / 2, MC_SCREEN_HEIGHT / 2 + 8, WHITE);
}

static void DrawPlaying(const Game *game)
{
    BeginMode3D(game->camera);

        DrawWorld(game->world);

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