/*
 * player.c - 玩家控制（feat/player）
 *
 * 實作要點：
 *   - 視角：GetMouseDelta() 位移增量（各平台一致）；按住 Alt 凍結視角
 *     讓游標自由移動，放開的轉換幀也跳過更新，避免游標移動量一次套入。
 *   - 移動：WASD 取視角水平投影方向，物理（feat/physics）負責重力、
 *     碰撞、加減速；Shift 疾跑、Space 跳躍。
 *   - 頭部搖晃：行走時依水平速度累積相位，攝影機上下＋輕微左右偏移；
 *     只影響 Player_CamPos()，不動物理剛體，停止時振幅衰減回 0。
 */
#include "player.h"
#include "raymath.h"
#include <math.h>

/* ============================================================
 * 內部常數
 * ============================================================ */

#define PLAYER_SENSITIVITY   0.15f  /* 滑鼠靈敏度（度／像素） */
#define PLAYER_MAX_PITCH     89.0f  /* 俯仰角上限（度） */

#define PLAYER_BOB_FREQ      1.6f   /* 相位增速係數（×水平速度） */
#define PLAYER_BOB_UP        0.05f  /* 上下偏移振幅（格） */
#define PLAYER_BOB_SIDE      0.03f  /* 左右偏移振幅（格） */
#define PLAYER_BOB_RISE      4.0f   /* 振幅上升速率（1/秒） */
#define PLAYER_BOB_FALL      6.0f   /* 振幅下降速率（1/秒） */
#define PLAYER_BOB_MIN_SPEED 0.5f   /* 觸發搖晃的最低水平速度（格／秒） */

/* ============================================================
 * 內部工具
 * ============================================================ */

/* 朝目標值移動，最多改變 maxDelta */
static float MoveToward(float v, float target, float maxDelta)
{
    float diff = target - v;
    if (diff >  maxDelta) diff =  maxDelta;
    if (diff < -maxDelta) diff = -maxDelta;
    return v + diff;
}

/* ============================================================
 * 公開介面
 * ============================================================ */

void Player_Init(Player *p, float x, float y, float z, float yaw, float pitch)
{
    Physics_Init(&p->body, x, y, z);
    p->yaw      = yaw;
    p->pitch    = pitch;
    p->bobPhase = 0.0f;
    p->bobAmp   = 0.0f;
    p->speedTimer = 0.0f;
    /* 生命（feat/health）：初始化／重生時滿血滿氧 */
    p->health     = MC_PLAYER_MAX_HEALTH;
    p->air        = MC_PLAYER_MAX_AIR;
    p->regenTimer = 0.0f;
    p->hurtTimer  = 0.0f;
    p->hurtSoundCd = 0.0f;
}

void Player_Update(Player *p, const BlockWorld *world, float dt)
{
    if (dt <= 0.0f) return;

    /* ---- 視角：滑鼠位移增量；Alt 按住暫停、放開轉換幀跳過 ---- */
    static bool prevAlt = false;
    bool alt = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    bool altReleased = prevAlt && !alt;
    prevAlt = alt;

    if (!alt && !altReleased) {
        Vector2 mouse = GetMouseDelta();
        /* 游標 warp 尖峰防護：平台鎖定／解鎖游標或視窗管理器置中時，
         * 會產生兩軸同時 ≥ 半個螢幕尺寸的一次性巨大 delta（游標從角落
         * warp 到中心）。此類尖峰直接丟棄，避免視角瞬間甩向地面。 */
        float hw = GetScreenWidth()  * 0.5f;
        float hh = GetScreenHeight() * 0.5f;
        if (fabsf(mouse.x) < hw - 1.0f || fabsf(mouse.y) < hh - 1.0f) {
            p->yaw   -= mouse.x * PLAYER_SENSITIVITY;
            p->pitch -= mouse.y * PLAYER_SENSITIVITY;
        }
        if (p->pitch >  PLAYER_MAX_PITCH) p->pitch =  PLAYER_MAX_PITCH;
        if (p->pitch < -PLAYER_MAX_PITCH) p->pitch = -PLAYER_MAX_PITCH;
    }

    /* ---- 水平期望方向：前＝視角水平投影，右＝前×上 ---- */
    Vector3 fwd   = { sinf(p->yaw * DEG2RAD), 0.0f,
                      cosf(p->yaw * DEG2RAD) };
    Vector3 right = { -fwd.z, 0.0f, fwd.x };

    Vector3 wish = { 0.0f, 0.0f, 0.0f };
    if (IsKeyDown(KEY_W)) wish = Vector3Add(wish, fwd);
    if (IsKeyDown(KEY_S)) wish = Vector3Subtract(wish, fwd);
    if (IsKeyDown(KEY_D)) wish = Vector3Add(wish, right);
    if (IsKeyDown(KEY_A)) wish = Vector3Subtract(wish, right);

    /* ---- 物理：Shift 疾跑、Space 跳躍；吃肉加成期間速度套倍率 ---- */
    float speed = (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))
                ? MC_SPRINT_SPEED : MC_WALK_SPEED;
    if (p->speedTimer > 0.0f) {
        p->speedTimer -= dt;
        if (p->speedTimer < 0.0f) p->speedTimer = 0.0f;
        speed *= MC_EAT_BOOST_MULT;
    }
    Physics_Update(&p->body, world, dt, wish,
                   IsKeyDown(KEY_SPACE), speed);

    /* ---- 頭部搖晃：僅站立且有水平速度時累積 ---- */
    float hspeed = sqrtf(p->body.vel.x * p->body.vel.x +
                         p->body.vel.z * p->body.vel.z);
    if (p->body.grounded && hspeed > PLAYER_BOB_MIN_SPEED) {
        p->bobPhase += dt * hspeed * PLAYER_BOB_FREQ;
        p->bobAmp = MoveToward(p->bobAmp, 1.0f, PLAYER_BOB_RISE * dt);
    } else {
        p->bobAmp = MoveToward(p->bobAmp, 0.0f, PLAYER_BOB_FALL * dt);
    }
}

Vector3 Player_Dir(const Player *p)
{
    return (Vector3){
        .x = cosf(p->pitch * DEG2RAD) * sinf(p->yaw * DEG2RAD),
        .y = sinf(p->pitch * DEG2RAD),
        .z = cosf(p->pitch * DEG2RAD) * cosf(p->yaw * DEG2RAD),
    };
}

bool Player_EatMeat(Player *p, const Inventory *inv, Backpack *bp)
{
    if (!p || !inv || !bp) return false;

    BlockID sel = Inv_SelectedBlock(inv);
    if (sel != BLOCK_BEEF && sel != BLOCK_PORK) return false;
    if (Backpack_Count(bp, sel) <= 0) return false;

    Backpack_Consume(bp, sel);
    p->speedTimer = MC_EAT_BOOST_TIME;   /* 重吃重新計時（不疊加） */
    return true;
}

Vector3 Player_CamPos(const Player *p)
{
    Vector3 eye = Physics_EyePos(&p->body);

    /* 上下＋左右偏移：相位差 90 度形成橢圓軌跡 */
    float up   = sinf(p->bobPhase)              * PLAYER_BOB_UP   * p->bobAmp;
    float side = sinf(p->bobPhase + 1.5707963f) * PLAYER_BOB_SIDE * p->bobAmp;

    /* 左右偏移沿視角水平右向量 */
    Vector3 fwd   = { sinf(p->yaw * DEG2RAD), 0.0f,
                      cosf(p->yaw * DEG2RAD) };
    Vector3 right = { -fwd.z, 0.0f, fwd.x };

    return (Vector3){
        eye.x + right.x * side,
        eye.y + up,
        eye.z + right.z * side,
    };
}
