/*
 * physics.c - 玩家物理（feat/physics）
 *
 * 實作要點：
 *   - 逐軸 AABB 解析：單軸位移 -> 掃描重疊 solid 方塊 -> 吸附最近阻擋面。
 *     先 Y（判定 grounded）、再 X、後 Z，避免斜向卡角。
 *   - y<0 視為 solid：BlockWorld_Get 越界回 BLOCK_AIR，若不加此行
 *     玩家會直接掉出世界底部。
 *   - 子步進：單軸位移超過 PHYSICS_MAX_STEP（0.5 格）時拆成多步，
 *     防止高下落速度穿透薄地板。
 *   - 水平移動：朝目標速度加速（地面加速度高、空中較低），
 *     地面無輸入時以摩擦減速至停止；空中無輸入則保留動量。
 */
#include "physics.h"
#include <math.h>

/* ============================================================
 * 內部常數
 * ============================================================ */

#define PHYSICS_MAX_FALL_SPEED 60.0f  /* 終端下落速度（格／秒） */
#define PHYSICS_MAX_STEP       0.5f   /* 子步進最大位移（格） */
#define PHYSICS_MAX_DT         0.05f  /* dt 截頂（防卡頓幀穿透） */

#define PHYSICS_ACCEL_GROUND   40.0f  /* 地面水平加速度（格／秒^2） */
#define PHYSICS_ACCEL_AIR      12.0f  /* 空中水平加速度（較弱） */
#define PHYSICS_FRICTION       30.0f  /* 地面無輸入摩擦減速度 */

#define PHYSICS_EYE_OFFSET     0.18f  /* 眼睛距頭頂的距離 */

/*
 * 接觸判定 epsilon：AABB 精確貼合方塊表面時，浮點誤差（如 1.3-0.3 != 1.0）
 * 會讓「貼合」被誤判為「嵌入」，Y 軸解析因而把玩家吸附到樹幹／樹冠頂端
 * （撞樹即傳送 bug）。加入此 epsilon 後，貼合（含 1e-4 以內的誤差）不算
 * 重疊；任何真正嵌入（>= 每幀最小位移 ~0.009）仍正常解析。
 */
#define PHYSICS_CONTACT_EPS    0.0001f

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

/* 該座標軸是否為 solid；y<0 視為 solid（防止掉出世界） */
static bool SolidAt(const BlockWorld *world, int x, int y, int z)
{
    if (y < 0) return true;
    if (y >= MC_CHUNK_HEIGHT) return false;
    return Blocks_GetDef(BlockWorld_Get(world, x, y, z))->solid;
}

/* 剛體 AABB 在各軸的 min/max */
static float BodyMin(const PhysicsBody *b, int axis)
{
    if (axis == 0) return b->pos.x - b->halfWidth;
    if (axis == 1) return b->pos.y;
    return b->pos.z - b->halfWidth;
}

static float BodyMax(const PhysicsBody *b, int axis)
{
    if (axis == 0) return b->pos.x + b->halfWidth;
    if (axis == 1) return b->pos.y + b->height;
    return b->pos.z + b->halfWidth;
}

/* pos 到 AABB 上緣（+）／下緣（-）的距離 */
static float BodyExtentHigh(const PhysicsBody *b, int axis)
{
    return (axis == 1) ? b->height : b->halfWidth;
}

static float BodyExtentLow(const PhysicsBody *b, int axis)
{
    return (axis == 1) ? 0.0f : b->halfWidth;
}

static float GetAxisVel(const PhysicsBody *b, int axis)
{
    return (axis == 0) ? b->vel.x : (axis == 1) ? b->vel.y : b->vel.z;
}

static void SetAxisVel(PhysicsBody *b, int axis, float v)
{
    if (axis == 0)      b->vel.x = v;
    else if (axis == 1) b->vel.y = v;
    else                b->vel.z = v;
}

static float *AxisPtr(PhysicsBody *b, int axis)
{
    if (axis == 0) return &b->pos.x;
    if (axis == 1) return &b->pos.y;
    return &b->pos.z;
}

/* 方塊 (x,y,z) 是否與剛體 AABB 重疊（嚴格半開區間測試＋接觸 epsilon，
 * 精確貼合不算重疊，見 PHYSICS_CONTACT_EPS） */
static bool OverlapsSolidAABB(const PhysicsBody *b, const BlockWorld *w,
                              int x, int y, int z)
{
    if (!SolidAt(w, x, y, z)) return false;
    return (x < BodyMax(b, 0) - PHYSICS_CONTACT_EPS) &&
           (x + 1.0f > BodyMin(b, 0) + PHYSICS_CONTACT_EPS) &&
           (y < BodyMax(b, 1) - PHYSICS_CONTACT_EPS) &&
           (y + 1.0f > BodyMin(b, 1) + PHYSICS_CONTACT_EPS) &&
           (z < BodyMax(b, 2) - PHYSICS_CONTACT_EPS) &&
           (z + 1.0f > BodyMin(b, 2) + PHYSICS_CONTACT_EPS);
}

/* 剛體 AABB 是否與任何 solid 方塊重疊（去嵌入安全檢查用） */
static bool BodyOverlapsAny(const PhysicsBody *b, const BlockWorld *w)
{
    int x0 = (int)floorf(BodyMin(b, 0)), x1 = (int)floorf(BodyMax(b, 0));
    int y0 = (int)floorf(BodyMin(b, 1)), y1 = (int)floorf(BodyMax(b, 1));
    int z0 = (int)floorf(BodyMin(b, 2)), z1 = (int)floorf(BodyMax(b, 2));
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++)
                if (OverlapsSolidAABB(b, w, x, y, z)) return true;
    return false;
}

/* ============================================================
 * 單軸位移＋碰撞解析
 * ============================================================ */

/*
 * 沿單一軸移動並解析該軸碰撞：
 *   1. 位移拆成 <= PHYSICS_MAX_STEP 的子步（防穿透）
 *   2. 每個子步後掃描 AABB 覆蓋範圍（超集），取沿移動方向
 *      最近的阻擋面吸附，該軸速度歸零
 *   3. Y 軸向下碰撞時標記 grounded
 */
/*
 * v==0 去嵌入：剛體在此軸速度為 0 但 AABB 嵌入 solid 時（例如損壞存檔
 * 把方塊放進身體、或世界生成重疊），沿此軸推到最近無重疊的面；
 * +／− 兩方向取較小位移，推出後若仍與任何 solid 重疊（例如推出方向
 * 是地板或另一面牆）則還原，等速度非零時由正常碰撞解析處理。
 */
static void DepenetrateAxis(PhysicsBody *b, const BlockWorld *w, int axis)
{
    int x0 = (int)floorf(BodyMin(b, 0)), x1 = (int)floorf(BodyMax(b, 0));
    int y0 = (int)floorf(BodyMin(b, 1)), y1 = (int)floorf(BodyMax(b, 1));
    int z0 = (int)floorf(BodyMin(b, 2)), z1 = (int)floorf(BodyMax(b, 2));

    float best = 0.0f;
    bool  found = false;

    for (int y = y0; y <= y1; y++) {
        for (int z = z0; z <= z1; z++) {
            for (int x = x0; x <= x1; x++) {
                if (!OverlapsSolidAABB(b, w, x, y, z)) continue;
                int hb = (axis == 0) ? x : (axis == 1) ? y : z;
                /* +方向：BODY 下緣推到方塊遠面；−方向：上緣推到方塊近面 */
                float dp = ((float)hb + 1.0f) - BodyMin(b, axis);
                float dm = ((float)hb)       - BodyMax(b, axis);
                float cand = (fabsf(dp) <= fabsf(dm)) ? dp : dm;
                if (!found || fabsf(cand) < fabsf(best)) {
                    best  = cand;
                    found = true;
                }
            }
        }
    }
    if (!found) return;

    float old = *AxisPtr(b, axis);
    *AxisPtr(b, axis) = old + best;
    if (BodyOverlapsAny(b, w))          /* 推出後仍嵌入：還原，避免越推越深 */
        *AxisPtr(b, axis) = old;
}

static void MoveAxis(PhysicsBody *b, const BlockWorld *w,
                     float dt, int axis)
{
    float v = GetAxisVel(b, axis);
    if (v == 0.0f) {
        DepenetrateAxis(b, w, axis);   /* 靜止但嵌入：去嵌入（見函式註解） */
        return;
    }

    float dist  = v * dt;
    int   steps = (int)ceilf(fabsf(dist) / PHYSICS_MAX_STEP);
    if (steps < 1) steps = 1;
    float sdt = dt / (float)steps;

    for (int s = 0; s < steps; s++) {
        *AxisPtr(b, axis) += v * sdt;

        /* AABB 覆蓋的方塊座標範圍（超集，由嚴格重疊測試過濾） */
        int x0 = (int)floorf(BodyMin(b, 0)), x1 = (int)floorf(BodyMax(b, 0));
        int y0 = (int)floorf(BodyMin(b, 1)), y1 = (int)floorf(BodyMax(b, 1));
        int z0 = (int)floorf(BodyMin(b, 2)), z1 = (int)floorf(BodyMax(b, 2));

        bool hit = false;
        int  best = 0;

        for (int y = y0; y <= y1; y++) {
            for (int z = z0; z <= z1; z++) {
                for (int x = x0; x <= x1; x++) {
                    if (!OverlapsSolidAABB(b, w, x, y, z)) continue;
                    int hb = (axis == 0) ? x : (axis == 1) ? y : z;
                    /* v>0 取最小座標（+方向最近面），v<0 取最大 */
                    if (!hit || (v > 0.0f ? hb < best : hb > best)) {
                        best = hb;
                        hit  = true;
                    }
                }
            }
        }

        if (!hit) continue;

        /* 吸附到方塊表面 */
        if (v > 0.0f) {
            *AxisPtr(b, axis) = (float)best - BodyExtentHigh(b, axis);
        } else {
            *AxisPtr(b, axis) = (float)(best + 1) + BodyExtentLow(b, axis);
        }
        SetAxisVel(b, axis, 0.0f);
        if (axis == 1 && v < 0.0f) b->grounded = true;
        return;
    }
}

/* ============================================================
 * 公開介面
 * ============================================================ */

void Physics_Init(PhysicsBody *body, float x, float y, float z)
{
    body->pos       = (Vector3){ x, y, z };
    body->vel       = (Vector3){ 0.0f, 0.0f, 0.0f };
    body->halfWidth = MC_PLAYER_WIDTH * 0.5f;
    body->height    = MC_PLAYER_HEIGHT;
    body->grounded  = false;
}

void Physics_Update(PhysicsBody *b, const BlockWorld *w,
                    float dt, Vector3 wish, bool wantJump, float speed)
{
    if (dt <= 0.0f) return;
    if (dt > PHYSICS_MAX_DT) dt = PHYSICS_MAX_DT;

    /* 跳躍：僅站立時生效 */
    if (wantJump && b->grounded) {
        b->vel.y = MC_JUMP_SPEED;
        b->grounded = false;
    }

    /* 水平移動：wish 只取水平分量，長度 > 1 時正規化 */
    wish.y = 0.0f;
    float wlen = sqrtf(wish.x * wish.x + wish.z * wish.z);
    if (wlen > 1.0f) {
        wish.x /= wlen;
        wish.z /= wlen;
        wlen = 1.0f;
    }

    float tx = wish.x * speed;
    float tz = wish.z * speed;
    if (wlen > 0.0f || b->grounded) {
        float accel = (b->grounded ? PHYSICS_ACCEL_GROUND
                                   : PHYSICS_ACCEL_AIR) * dt;
        b->vel.x = MoveToward(b->vel.x, tx, accel);
        b->vel.z = MoveToward(b->vel.z, tz, accel);
    }
    /* 地面且無輸入：摩擦減速 */
    if (wlen == 0.0f && b->grounded) {
        float f = PHYSICS_FRICTION * dt;
        b->vel.x = MoveToward(b->vel.x, 0.0f, f);
        b->vel.z = MoveToward(b->vel.z, 0.0f, f);
    }

    /* 重力（含終端速度） */
    b->vel.y -= MC_GRAVITY * dt;
    if (b->vel.y < -PHYSICS_MAX_FALL_SPEED)
        b->vel.y = -PHYSICS_MAX_FALL_SPEED;

    /* 碰撞解析：Y 先（判定 grounded）、再 X、後 Z */
    b->grounded = false;
    MoveAxis(b, w, dt, 1);
    MoveAxis(b, w, dt, 0);
    MoveAxis(b, w, dt, 2);
}

Vector3 Physics_EyePos(const PhysicsBody *b)
{
    return (Vector3){ b->pos.x,
                      b->pos.y + b->height - PHYSICS_EYE_OFFSET,
                      b->pos.z };
}