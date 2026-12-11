/*
 * main.c - 遊戲進入點與主迴圈骨架
 *
 * 目前內容：
 *   - 初始化視窗與 3D 攝影機
 *   - 建立一塊示範地面與幾顆方塊
 *   - 游標控制：預設隱藏游標、視角用「手动置中回弹」驱动（無限轉視角），
 *     按住 Alt 時才顯示游標（WSLg 不支援 GLFW 游標鎖定，故改手動回弹）
 *   - 主迴圈：處理工序 -> 更新 -> 繪製
 *
 * 之後的世界生成、方塊系統、玩家控制等
 * 都會掛進 UpdateGame() / DrawGame() 中。
 */
#include "Minecraft.h"
#include "raylib.h"
#include "raymath.h"

/* ============================================================
 * 全域遊戲狀態（之後拆到各子系統）
 * ============================================================ */
typedef struct Game {
    GameState state;
    bool      debugCam;      /* 除錯自由飛行攝影機 */
    bool      cursorShown;   /* Alt 按住時游標可見（解鎖） */
    Camera3D  camera;
    float     yaw;
    float     pitch;
} Game;

/* ============================================================
 * 示範場景：地面 + 方塊柱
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

    game->state   = STATE_PLAYING;
    game->debugCam = true;
    game->yaw     = 0.0f;
    game->pitch   = -20.0f;

    /* 預設隱藏游標；視角改用「手动置中回弹」驱动（见 UpdateGame），
     * 不再依赖 GLFW 游标锁定（WSLg 不支持） */
    HideCursor();
    game->cursorShown = false;
    /* 初始把游标放到屏幕中心，避免第一帧因游标偏离中心造成视角跳变 */
    SetMousePosition(GetScreenWidth() / 2, GetScreenHeight() / 2);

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
 * 更新邏輯（之後掛玩家控制、世界模擬...）
 * ============================================================ */
static void UpdateGame(Game *game, float dt)
{
    (void)dt; /* TODO: 物理、世界生成、生物 AI... */

    if (game->state != STATE_PLAYING) return;

    /* --- 游標控制：預設隱藏游標，視角用「手动置中回弹」驱动；
     *     按住 Alt（左右均可）時解鎖游標（顯示、恢复自由移动） --- */
    bool altHeld = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    bool cursorToggled = (altHeld != game->cursorShown);

    if (cursorToggled) {
        game->cursorShown = altHeld;
        if (altHeld) ShowCursor();   /* Alt 按住：顯示游標 */
        else         HideCursor();   /* Alt 放開：隱藏游標 */
    }

    /* --- 除錯用自由飛行攝影機（WASD + 滑鼠） --- */
    if (game->debugCam) {
        /* 滑鼠控制視角（向右移→視角向右，向上移→視角向上）。
         * 讀「絕對座標」GetMousePosition()，算它相對屏幕中心的偏移来轉視角，
         * 再用 SetMousePosition 回弹置中 → 游標永遠撞不到邊界、可無限轉，
         * 且不受 WSLg 的 GetMouseDelta() 异常影响。 */
        if (!altHeld) {
            float cx = GetScreenWidth()  * 0.5f;
            float cy = GetScreenHeight() * 0.5f;
            if (!cursorToggled) {    /* 切換當幀跳過視角更新，避免游標回弹置中造成跳變 */
                Vector2 mouse = GetMousePosition();
                game->yaw   -= (mouse.x - cx) * 0.15f;
                game->pitch -= (mouse.y - cy) * 0.15f;
                if (game->pitch >  89.0f) game->pitch =  89.0f;
                if (game->pitch < -89.0f) game->pitch = -89.0f;
            }
            SetMousePosition((int)cx, (int)cy);   /* 回弹置中 → 無限轉視角 */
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

    /* ESC 離開 */
    if (IsKeyPressed(KEY_ESCAPE)) game->state = STATE_QUIT;
    /* F 切換除錯攝影機 */
    if (IsKeyPressed(KEY_F))      game->debugCam = !game->debugCam;
}

/* ============================================================
 * 繪製邏輯（之後掛 chunk 渲染、HUD...）
 * ============================================================ */
static void DrawGame(const Game *game)
{
    BeginMode3D(game->camera);

        /* 天空背景由 ClearBackground 處理，這裡畫地面與方塊 */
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

    /* --- HUD --- */
    DrawRectangle(0, MC_SCREEN_HEIGHT - 28, MC_SCREEN_WIDTH, 28,
                  (Color){ 0, 0, 0, 140 });
    DrawText(TextFormat("%s v%s  |  FPS: %d  |  F: 切換攝影機  Alt: 顯示游標  ESC: 離開",
                        MC_NAME, MC_VERSION, GetFPS()),
             8, MC_SCREEN_HEIGHT - 22, 16, RAYWHITE);

    /* 十字準星 */
    DrawLine(MC_SCREEN_WIDTH / 2 - 8, MC_SCREEN_HEIGHT / 2,
             MC_SCREEN_WIDTH / 2 + 8, MC_SCREEN_HEIGHT / 2, WHITE);
    DrawLine(MC_SCREEN_WIDTH / 2, MC_SCREEN_HEIGHT / 2 - 8,
             MC_SCREEN_WIDTH / 2, MC_SCREEN_HEIGHT / 2 + 8, WHITE);
}

/* ============================================================
 * 進入點
 * ============================================================ */
int main(void)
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
    return 0;
}
