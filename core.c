/*
 * core.c - 核心引擎：視窗、主迴圈、狀態機（feat/core）
 *
 * 本檔案負責：
 *   - 視窗初始化與清理
 *   - 主迴圈：更新 -> 繪製（目標 60 FPS）
 *   - 依遊戲狀態（GameState）分派更新與繪製
 *
 * 註：下方的除錯攝影機（WASD＋滑鼠視角）與示範場景屬「暫置」內容，
 * 之後由對應分支接手：
 *   - 除錯攝影機／視角控制 -> feat/player
 *   - 示範場景繪製         -> feat/rendering / feat/world-gen
 *   - HUD／十字準星        -> feat/gui
 */
#include "core.h"
#include "Minecraft.h"
#include "raylib.h"
#include "raymath.h"

/* ============================================================
 * 遊戲狀態（之後各子系統將嵌入此結構）
 * ============================================================ */
typedef struct Game {
    GameState state;
    bool      debugCam;      /* 【暫置】除錯自由飛行攝影機，feat/player 接手 */
    Camera3D  camera;
    float     yaw;
    float     pitch;
} Game;

/* ============================================================
 * 【暫置】示範場景：地面＋方塊柱（feat/rendering 將以 chunk 渲染取代）
 * ============================================================ */
#define DEMO_GROUND_SIZE 40.0f

typedef struct {
    Vector3 position;
    Color   color;
} DemoBlock;

static DemoBlock demoBlocks[] = {
    { {  0.0f, 0.5f,   0.0f }, (Color){ 120,  80,  40, 255 } }, /* 木頭色 */
    { {  1.0f, 0.5f,   0.0f }, (Color){ 130,  90,  50, 255 } },
    { {  2.0f, 0.5f,   0.0f }, (Color){ 140, 100,  60, 255 } },
    { {  0.0f, 1.5f,   0.0f }, (Color){  90, 160,  70, 255 } }, /* 草色 */
    { {  0.0f, 2.5f,   0.0f }, (Color){ 100, 100, 100, 255 } }, /* 石頭色 */
    { { -2.0f, 0.5f,   3.0f }, (Color){ 210, 190, 130, 255 } }, /* 沙色 */
    { { -2.0f, 1.5f,   3.0f }, (Color){ 210, 190, 130, 255 } },
};

static const int demoBlockCount =
    (int)(sizeof(demoBlocks) / sizeof(demoBlocks[0]));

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
    game->pitch    = -20.0f;

    game->camera = (Camera3D){
        .position = (Vector3){ 8.0f, 6.0f, 8.0f },
        .target   = (Vector3){ 0.0f, 1.0f, 0.0f },
        .up       = (Vector3){ 0.0f, 1.0f, 0.0f },
        .fovy     = 70.0f,
        .projection = CAMERA_PERSPECTIVE,
    };
}

static void ShutdownGame(void)
{
    CloseWindow();
}

/* ============================================================
 * 更新：狀態機分派
 * ============================================================ */

/* 【暫置】除錯用自由飛行攝影機（WASD＋滑鼠），feat/player 接手 */
static void UpdateDebugCamera(Game *game)
{
    /* 滑鼠控制視角（向右移→視角向右，向上移→視角向上）。
     * 用位移增量 GetMouseDelta()：穩定、不自轉、yaw＋pitch 都正常。
     * 按住右鍵時凍結視角，讓游標可自由移動（重新定位或操作 UI）；
     * 放開右鍵恢復。放開的那一幀跳過更新，避免游標移動量一次套入造成跳動。 */
    static bool prevRmb = false;
    bool rmb = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
    bool rmbReleased = prevRmb && !rmb;   /* 放開的轉換幀 */
    prevRmb = rmb;

    if (!rmb && !rmbReleased) {
        Vector2 mouse = GetMouseDelta();
        game->yaw   -= mouse.x * 0.15f;
        game->pitch -= mouse.y * 0.15f;
        if (game->pitch >  89.0f) game->pitch =  89.0f;
        if (game->pitch < -89.0f) game->pitch = -89.0f;
    }

    /* 視角方向向量 */
    Vector3 dir = {
        .x = cosf(game->pitch * DEG2RAD) * sinf(game->yaw * DEG2RAD),
        .y = sinf(game->pitch * DEG2RAD),
        .z = cosf(game->pitch * DEG2RAD) * cosf(game->yaw * DEG2RAD),
    };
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

static void UpdatePlaying(Game *game, float dt)
{
    (void)dt; /* TODO: 之後掛物理、世界模擬等子系統 */

    if (game->debugCam) {
        UpdateDebugCamera(game);
    }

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
static void DrawPlaying(const Game *game)
{
    BeginMode3D(game->camera);

        /* 【暫置】示範地面與方塊（feat/rendering 將以 chunk mesh 取代） */
        DrawPlane(Vector3Zero(),
                  (Vector2){ DEMO_GROUND_SIZE, DEMO_GROUND_SIZE },
                  (Color){ 96, 170, 96, 255 });   /* 草地 */

        /* 地面格線 */
        for (int i = -(int)(DEMO_GROUND_SIZE / 2);
             i <= (int)(DEMO_GROUND_SIZE / 2); i += 4) {
            DrawLine3D((Vector3){ (float)i, 0.01f, -DEMO_GROUND_SIZE / 2 },
                       (Vector3){ (float)i, 0.01f,  DEMO_GROUND_SIZE / 2 },
                       LIGHTGRAY);
            DrawLine3D((Vector3){ -DEMO_GROUND_SIZE / 2, 0.01f, (float)i },
                       (Vector3){  DEMO_GROUND_SIZE / 2, 0.01f, (float)i },
                       LIGHTGRAY);
        }

        /* 示範方塊 */
        for (int i = 0; i < demoBlockCount; i++) {
            DrawCube(demoBlocks[i].position, 1.0f, 1.0f, 1.0f,
                     demoBlocks[i].color);
            DrawCubeWires(demoBlocks[i].position, 1.0f, 1.0f, 1.0f, BLACK);
        }

    EndMode3D();

    /* 【暫置】HUD（feat/gui 接手） */
    DrawRectangle(0, MC_SCREEN_HEIGHT - 28, MC_SCREEN_WIDTH, 28,
                  (Color){ 0, 0, 0, 140 });
    DrawText(TextFormat("%s v%s  |  FPS: %d  |  F: 切換攝影機  右鍵按住: 暫停視角  ESC: 離開",
                        MC_NAME, MC_VERSION, GetFPS()),
             8, MC_SCREEN_HEIGHT - 22, 16, RAYWHITE);

    /* 十字準星 */
    DrawLine(MC_SCREEN_WIDTH / 2 - 8, MC_SCREEN_HEIGHT / 2,
             MC_SCREEN_WIDTH / 2 + 8, MC_SCREEN_HEIGHT / 2, WHITE);
    DrawLine(MC_SCREEN_WIDTH / 2, MC_SCREEN_HEIGHT / 2 - 8,
             MC_SCREEN_WIDTH / 2, MC_SCREEN_HEIGHT / 2 + 8, WHITE);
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

    ShutdownGame();
}