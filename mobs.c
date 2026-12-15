/*
 * mobs.c - 動物模組實作（feat/mobs）
 *
 * 實作要點：
 *   - 生成：於半徑 32 格內隨機取點，由上而下掃描地表（第一個
 *     solid 且非流體的方塊），動物置於其上一格；找不到地表則跳過。
 *   - 補充生成：數量低於 MOBS_RESPAWN_MIN 時，每 MOBS_RESPAWN_INTERVAL
 *     秒嘗試於玩家附近（10~24 格）生成 1 隻，防止動物被殺光後永久滅絕。
 *   - 繁殖：同種動物彼此距離 ≤ MOBS_BREED_DIST 且總數未達 MOBS_MAX 時，
 *     每 MOBS_BREED_INTERVAL 秒以 MOBS_BREED_CHANCE 機率於雙親附近生子。
 *   - 漫遊 AI：wanderTimer 到期時決定「行走（隨機新方向）」或
 *     「站立」，持續 2~6 秒；物理完全復用 Physics_Update。
 *   - 邊界：離生成中心超過 MOBS_ROAM_RADIUS 時強制朝中心走，
 *     避免動物散落到未生成地形的深處。
 *   - 叫聲：soundTimer 到期且玩家在 MOBS_AUDIBLE_DIST 內才播放，
 *     避免遠處動物無效噪音；餵食時立即播放＋愛心粒子。
 *   - 繪製：共用立方體模型＋DrawModelEx 縮放/旋轉，依物種繪製
 *     結構化模型（牛/羊/豬/雞：口鼻、耳、角、尾、翅…），
 *     動物面朝移動方向；腿部繞髖部對角擺動（walkPhase 動畫）、
 *     行走時身體微微起伏；愛心粒子為頭頂上方上浮的小立方體，
 *     隨剩餘時間淡出。
 *   - 戰鬥：Mobs_Damage 扣血＋紅閃＋痛叫；生命歸零時移除該隻
 *     （與最後一隻交換）並把掉落物收入物品欄。
 */
#include "mobs.h"
#include "raymath.h"
#include <math.h>
#include <stdlib.h>

/* ============================================================
 * 內部常數
 * ============================================================ */

#define MOBS_SPAWN_RADIUS   32.0f  /* 生成半徑（格，繞生成點 8,8） */
#define MOBS_ROAM_RADIUS    48.0f  /* 漫遊半徑上限（超過則折返） */
#define MOBS_RESPAWN_MAX_DIST 24.0f /* 補充生成點與玩家最大距離（格） */
#define MOBS_WANDER_MIN     2.0f   /* 單次行走／站立最短秒數 */
#define MOBS_WANDER_MAX     6.0f   /* 單次行走／站立最長秒數 */
#define MOBS_SOUND_MIN      4.0f   /* 叫聲間隔下限（秒） */
#define MOBS_SOUND_MAX      12.0f  /* 叫聲間隔上限（秒） */
#define MOBS_HEART_TIME     2.0f   /* 愛心粒子持續秒數 */
#define MOBS_HURT_TIME      0.35f  /* 受擊紅閃持續秒數 */

/* 各動物外觀／體型／速度／叫聲／生命／掉落對照表 */
typedef struct MobTraits {
    Color bodyColor;
    Color headColor;
    float halfWidth;   /* AABB 水平半徑 */
    float height;      /* AABB 高度 */
    float speed;       /* 行走速度（格／秒） */
    AnimalSound sound;
    float maxHealth;   /* 生命上限（生成時即滿血） */
    BlockID drop;      /* 死亡掉落物（BLOCK_AIR＝不掉落） */
    int   dropCount;   /* 掉落數量 */
} MobTraits;

static const MobTraits mobTraits[MOB_TYPE_COUNT] = {
    [MOB_COW]     = { { 110,  80,  55, 255 }, { 140, 105,  75, 255 },
                      0.45f, 1.4f, 1.2f, ANIMAL_COW,
                      10.0f, BLOCK_BEEF, 2 },
    [MOB_SHEEP]   = { { 235, 235, 225, 255 }, { 210, 210, 200, 255 },
                      0.40f, 1.2f, 1.3f, ANIMAL_SHEEP,
                      8.0f, BLOCK_WOOL, 1 },
    [MOB_PIG]     = { { 235, 150, 150, 255 }, { 245, 170, 170, 255 },
                      0.35f, 1.0f, 1.5f, ANIMAL_PIG,
                      8.0f, BLOCK_PORK, 2 },
    [MOB_CHICKEN] = { { 245, 245, 240, 255 }, { 250, 250, 245, 255 },
                      0.20f, 0.7f, 1.8f, ANIMAL_CHICKEN,
                      4.0f, BLOCK_FEATHER, 1 },
};

/* ============================================================
 * 內部工具
 * ============================================================ */

/* 由上而下掃描 (x, z) 的地表：回傳第一格 solid 非流體方塊的 y；
 * 找不到（純水／懸空）回傳 -1 */
static int FindSurfaceY(const BlockWorld *world, int x, int z)
{
    for (int y = MC_CHUNK_HEIGHT - 1; y > 0; y--) {
        u8 id = BlockWorld_Get(world, x, y, z);
        if (id == BLOCK_AIR) continue;
        const BlockDef *def = Blocks_GetDef(id);
        if (def->solid && !def->transparent)
            return y;
    }
    return -1;
}

/* 取得動物 AABB 中心與半徑（射線相交用） */
static void MobAabb(const Mob *m, Vector3 *center, Vector3 *half)
{
    *center = (Vector3){ m->body.pos.x,
                         m->body.pos.y + m->body.height * 0.5f,
                         m->body.pos.z };
    *half = (Vector3){ m->body.halfWidth,
                       m->body.height * 0.5f,
                       m->body.halfWidth };
}

/* 射線 vs AABB（slab 法）；回傳是否相交，相交時以 *tOut 給出距離 */
static bool RayAabb(Vector3 origin, Vector3 dir,
                    Vector3 center, Vector3 half, float maxDist,
                    float *tOut)
{
    float tmin = 0.0f, tmax = maxDist;
    const float *o = (const float *)&origin;
    const float *d = (const float *)&dir;
    const float *c = (const float *)&center;
    const float *h = (const float *)&half;

    for (int i = 0; i < 3; i++) {
        if (fabsf(d[i]) < 1e-8f) {
            /* 平行於該軸：若origin在盒外則不相交 */
            if (o[i] < c[i] - h[i] || o[i] > c[i] + h[i])
                return false;
            continue;
        }
        float t1 = (c[i] - h[i] - o[i]) / d[i];
        float t2 = (c[i] + h[i] - o[i]) / d[i];
        if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
        if (t1 > tmin) tmin = t1;
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return false;
    }
    if (tOut) *tOut = tmin;
    return true;
}

/* 於 (x, z) 的地表生成指定型別動物：驗證地表存在且頭頂兩格非 solid；
 * 成功回傳 true（動物已入列、滿血），失敗回傳 false（呼叫端可換點重試） */
static bool Mobs_SpawnAt(MobSystem *sys, const BlockWorld *world,
                         int x, int z, MobType type)
{
    if (sys->count >= MOBS_MAX) return false;

    int sy = FindSurfaceY(world, x, z);
    /* 地表驗證：地表上兩格須非 solid（牛／羊高度 > 1.0，
     * 需兩格空間），避免動物生成在樹葉／岩檐下方等密閉空間 */
    if (sy >= 0) {
        for (int dy = 1; dy <= 2; dy++) {
            u8 above = BlockWorld_Get(world, x, sy + dy, z);
            if (Blocks_GetDef(above)->solid) return false;
        }
    } else {
        return false;
    }

    Mob *m = &sys->mobs[sys->count++];
    m->type = type;
    m->walking = false;
    m->heartTimer = 0.0f;
    m->walkPhase = 0.0f;
    m->yaw = (float)GetRandomValue(0, 359);
    m->wanderTimer = (float)GetRandomValue(0, 30) / 10.0f;
    m->soundTimer = MOBS_SOUND_MIN +
                    (float)GetRandomValue(0, 80) / 10.0f;

    Physics_Init(&m->body, (float)x + 0.5f, (float)sy + 1.0f,
                 (float)z + 0.5f);
    Mobs_ApplyTraits(m);
    m->health = mobTraits[m->type].maxHealth;   /* 生成即滿血 */
    m->hurtTimer = 0.0f;
    return true;
}

/* 嘗試於玩家附近補充生成 1 隻（定時補充生成用）：
 * 隨機方向、距離 MOBS_RESPAWN_MIN_DIST ~ MOBS_RESPAWN_MAX_DIST，
 * 最多嘗試 8 個位置；全部無合法地表（未載入 chunk、深水池等）
 * 則本輪放棄，等計時器下一輪再試。BlockWorld_Get 對未載入區域
 * 安全回傳 AIR，不會越界。 */
static void Mobs_TryRespawn(MobSystem *sys, const BlockWorld *world,
                            Vector3 playerPos)
{
    if (sys->count >= MOBS_RESPAWN_MIN) return;

    const float span = MOBS_RESPAWN_MAX_DIST - MOBS_RESPAWN_MIN_DIST;
    for (int attempt = 0; attempt < 8; attempt++) {
        float ang  = (float)GetRandomValue(0, 359) * 0.01745329f;
        float dist = MOBS_RESPAWN_MIN_DIST +
                     (float)GetRandomValue(0, (int)(span * 10.0f)) / 10.0f;
        int x = (int)floorf(playerPos.x + sinf(ang) * dist);
        int z = (int)floorf(playerPos.z + cosf(ang) * dist);
        if (Mobs_SpawnAt(sys, world, x, z,
                         (MobType)GetRandomValue(0, MOB_TYPE_COUNT - 1)))
            return;
    }
}

/* 繁殖檢查（定時呼叫）：同種動物彼此距離 ≤ MOBS_BREED_DIST 且總數
 * 未達 MOBS_MAX 時，每對以 MOBS_BREED_CHANCE 機率在雙親中點附近生子；
 * 每輪最多生 1 隻（防止數量大爆炸）。新生兒與雙親同種，雙親觸發
 * 愛心粒子＋叫聲。全部位置皆無合法地表時本輪跳過（下輪再試）。 */
static void Mobs_TryBreed(MobSystem *sys, const BlockWorld *world)
{
    if (sys->count >= MOBS_MAX || sys->count < 2) return;

    const float d2max = MOBS_BREED_DIST * MOBS_BREED_DIST;
    for (int i = 0; i < sys->count; i++) {
        for (int j = i + 1; j < sys->count; j++) {
            Mob *a = &sys->mobs[i];
            Mob *b = &sys->mobs[j];
            if (a->type != b->type) continue;

            float dx = a->body.pos.x - b->body.pos.x;
            float dz = a->body.pos.z - b->body.pos.z;
            if (dx * dx + dz * dz > d2max) continue;
            if ((float)GetRandomValue(0, 999) >= MOBS_BREED_CHANCE * 1000.0f)
                continue;

            /* 生子位置：雙親中點附近 ±2 格，最多嘗試 6 個位置 */
            float mx = (a->body.pos.x + b->body.pos.x) * 0.5f;
            float mz = (a->body.pos.z + b->body.pos.z) * 0.5f;
            for (int attempt = 0; attempt < 6; attempt++) {
                int x = (int)floorf(mx + (float)GetRandomValue(-20, 20) / 10.0f);
                int z = (int)floorf(mz + (float)GetRandomValue(-20, 20) / 10.0f);
                if (Mobs_SpawnAt(sys, world, x, z, a->type)) {
                    a->heartTimer = MOBS_HEART_TIME;   /* 雙親愛心反饋 */
                    b->heartTimer = MOBS_HEART_TIME;
                    Audio_PlayAnimal(mobTraits[a->type].sound);
                    return;
                }
            }
        }
    }
}

/* ============================================================
 * 公開介面
 * ============================================================ */

void Mobs_Init(MobSystem *sys, const BlockWorld *world)
{
    sys->count = 0;
    sys->respawnTimer = MOBS_RESPAWN_INTERVAL;
    sys->breedTimer = MOBS_BREED_INTERVAL;

    for (int i = 0; i < MOBS_MAX; i++) {
        /* 隨機位置：生成點 (8, 8) 為中心的方形範圍內；
         * 找不到合法地表（深水池等）時最多重試 12 次，確保盡量生成 */
        for (int attempt = 0; attempt < 12; attempt++) {
            int x = 8 + GetRandomValue(-(int)MOBS_SPAWN_RADIUS,
                                       (int)MOBS_SPAWN_RADIUS);
            int z = 8 + GetRandomValue(-(int)MOBS_SPAWN_RADIUS,
                                       (int)MOBS_SPAWN_RADIUS);
            if (Mobs_SpawnAt(sys, world, x, z,
                             (MobType)GetRandomValue(0, MOB_TYPE_COUNT - 1)))
                break;
        }
    }

    TraceLog(LOG_INFO, "動物生成：%d 隻（半徑 %.0f 內）",
             sys->count, MOBS_SPAWN_RADIUS);
}

void Mobs_ApplyTraits(Mob *m)
{
    if (!m) return;
    const MobTraits *tr = &mobTraits[m->type];
    m->body.halfWidth = tr->halfWidth;
    m->body.height    = tr->height;
}

void Mobs_Update(MobSystem *sys, const BlockWorld *world,
                 float dt, Vector3 playerPos)
{
    /* dt 夾限：卡頓幀的巨大 dt 會讓 AI 計時器跳變、物理穿透 */
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.0f)  dt = 0.0f;

    for (int i = 0; i < sys->count; i++) {
        Mob *m = &sys->mobs[i];
        const MobTraits *tr = &mobTraits[m->type];

        /* ---- 漫遊 AI：計時到期換向或休息 ---- */
        m->wanderTimer -= dt;
        if (m->wanderTimer <= 0.0f) {
            /* 70% 機率開始行走（隨機新方向），30% 原地站立 */
            m->walking = (GetRandomValue(0, 9) < 7);
            if (m->walking)
                m->yaw = (float)GetRandomValue(0, 359);
            m->wanderTimer = MOBS_WANDER_MIN +
                             (float)GetRandomValue(0, 40) / 10.0f;
        }

        /* ---- 邊界折返：超出漫遊半徑時朝生成中心走 ---- */
        Vector3 toCenter = (Vector3){ 8.0f - m->body.pos.x, 0.0f,
                                      8.0f - m->body.pos.z };
        float dist = Vector3Length(toCenter);
        if (dist > MOBS_ROAM_RADIUS) {
            m->yaw = atan2f(toCenter.x, toCenter.z) * 57.29578f;
            m->walking = true;
            m->wanderTimer = fmaxf(m->wanderTimer, 2.0f);
        }

        /* ---- 物理：行走時給定方向期望速度（含空中轉向：動物掉下
         *  懸崖後仍能在空中微調方向；Physics_Update 內部以較弱的
         *  空中加速度處理，不會像地面般急轉） ---- */
        Vector3 wish = { 0.0f, 0.0f, 0.0f };
        bool wantJump = false;
        if (m->walking) {
            float rad = m->yaw * 0.01745329f;   /* 度 -> 弧度 */
            wish = (Vector3){ sinf(rad), 0.0f, cosf(rad) };

            /* ---- 自動跳上 1 格台階：行走且站立時，偵測 AABB 前緣外
             *  一格——腳底高度格為 solid 且其上兩格淨空即為 1 格台階，
             *  起跳（跳高 ~1.27 格足以越過 1 格）；2 格以上高牆不跳
             *  （頂著牆走到漫遊換向為止），避免對牆反覆起跳 ---- */
            if (m->body.grounded) {
                float ahead = m->body.halfWidth + 0.1f;
                int fx = (int)floorf(m->body.pos.x + sinf(rad) * ahead);
                int fz = (int)floorf(m->body.pos.z + cosf(rad) * ahead);
                int fy = (int)floorf(m->body.pos.y);
                if (Blocks_GetDef(BlockWorld_Get(world, fx, fy, fz))->solid &&
                    !Blocks_GetDef(BlockWorld_Get(world, fx, fy + 1, fz))->solid &&
                    !Blocks_GetDef(BlockWorld_Get(world, fx, fy + 2, fz))->solid)
                    wantJump = true;
            }
        }
        Physics_Update(&m->body, world, dt, wish, wantJump, tr->speed);

        /* ---- 腿部動畫相位：行走時依速度推進，站立時緩回中性 ---- */
        if (m->walking && m->body.grounded) {
            m->walkPhase += dt * tr->speed * 6.0f;
            if (m->walkPhase > 6.2831853f) m->walkPhase -= 6.2831853f;
        } else {
            float target = roundf(m->walkPhase / 3.14159265f) * 3.14159265f;
            m->walkPhase += (target - m->walkPhase) * fminf(1.0f, dt * 8.0f);
        }

        /* ---- 叫聲：計時到期且玩家夠近才播放 ---- */
        m->soundTimer -= dt;
        if (m->soundTimer <= 0.0f) {
            m->soundTimer = MOBS_SOUND_MIN +
                            (float)GetRandomValue(0, 80) / 10.0f;
            float distToPlayer = Vector3Distance(m->body.pos, playerPos);
            if (distToPlayer <= MOBS_AUDIBLE_DIST)
                Audio_PlayAnimal(tr->sound);
        }

        /* ---- 愛心粒子／受擊紅閃計時 ---- */
        if (m->heartTimer > 0.0f)
            m->heartTimer -= dt;
        if (m->hurtTimer > 0.0f)
            m->hurtTimer -= dt;
    }

    /* ---- 定時補充生成（防滅絕）：動物數低於 MOBS_RESPAWN_MIN 時，
     * 每 MOBS_RESPAWN_INTERVAL 秒於玩家附近嘗試生成 1 隻；
     * 數量回到門檻之上時計時器重置（確保下次低於門檻後等滿一個間隔） ---- */
    if (sys->count < MOBS_RESPAWN_MIN) {
        sys->respawnTimer -= dt;
        if (sys->respawnTimer <= 0.0f) {
            sys->respawnTimer = MOBS_RESPAWN_INTERVAL;
            Mobs_TryRespawn(sys, world, playerPos);
        }
    } else {
        sys->respawnTimer = MOBS_RESPAWN_INTERVAL;
    }

    /* ---- 定時繁殖檢查：同種動物接近且總數未達上限時機率生子 ---- */
    sys->breedTimer -= dt;
    if (sys->breedTimer <= 0.0f) {
        sys->breedTimer = MOBS_BREED_INTERVAL;
        Mobs_TryBreed(sys, world);
    }
}

/* ============================================================
 * 繪製工具：共用立方體模型 + DrawModelEx 旋轉/縮放
 * （DrawCube 僅軸對齊；DrawModelEx 可繞任意軸旋轉，
 *   使動物能面朝移動方向、腿部能繞髖部擺動）
 * ============================================================ */

/* 共用單位立方體模型（延遲載入；所有部位以此模型縮放繪製） */
static Model g_cubeModel = { 0 };
static bool  g_cubeReady = false;

static void EnsureCubeModel(void)
{
    if (g_cubeReady) return;
    /* GenMeshCube 內部已 UploadMesh（GPU 資料就緒）；LoadModelFromMesh
     * 為「淺拷貝」——模型與 mesh 共用同一份 CPU 資料指標與 VAO/VBO，
     * 因此【不可】在此 UnloadMesh(mesh)，否則會釋放共用資料、刪除 GPU
     * 物件，使模型引用已釋放記憶體（use-after-free）而無法繪製。
     * g_cubeModel 為靜態全域、與程式同生命週期，資料由其持有。 */
    Mesh mesh = GenMeshCube(1.0f, 1.0f, 1.0f);
    g_cubeModel = LoadModelFromMesh(mesh);
    g_cubeReady = true;
}

/* 局部座標（x=右, y=上, z=前）-> 世界座標（繞 Y 軸 yaw） */
static Vector3 MobLocal(Vector3 base, float rad,
                        float lx, float ly, float lz)
{
    float s = sinf(rad), c = cosf(rad);
    return (Vector3){ base.x + c*lx + s*lz,
                      base.y + ly,
                      base.z - s*lx + c*lz };
}

/* 繪製一個部位：局部偏移＋尺寸＋顏色，跟隨動物 yaw 旋轉 */
static void DrawPart(Vector3 base, float rad,
                     float lx, float ly, float lz,
                     float sx, float sy, float sz, Color col)
{
    DrawModelEx(g_cubeModel, MobLocal(base, rad, lx, ly, lz),
                (Vector3){ 0.0f, 1.0f, 0.0f }, rad*57.29578f,
                (Vector3){ sx, sy, sz }, col);
}

/* 繪製一隻腳：hip 為髖部（局部座標），angleDeg 為擺動角，
 * 繞「右軸」以髖部為支點旋轉（腳中心隨之平移，腳口不脫離） */
static void DrawLeg(Vector3 base, float rad, Vector3 hip,
                    float w, float len, float angleDeg, Color col)
{
    float th = angleDeg * 0.01745329f;
    float s = sinf(rad), c = cosf(rad);
    float half = len * 0.5f;
    /* 腳中心＝髖部＋繞右軸旋轉後的 (0,-half,0) 偏移（局部空間） */
    Vector3 ctr = { hip.x - s*half*sinf(th),
                    hip.y - half*cosf(th),
                    hip.z - c*half*sinf(th) };
    DrawModelEx(g_cubeModel, MobLocal(base, rad, ctr.x, ctr.y, ctr.z),
                (Vector3){ c, 0.0f, -s }, angleDeg,
                (Vector3){ w, len, w }, col);
}

/* 四足動物的腿部：對角步態（前左＋後左同相、前右＋後右反相） */
static void DrawQuadrupedLegs(Vector3 base, float rad, float phase,
                              float hipY, float legLen, float legW,
                              float hipX, float hipZ, Color col)
{
    float swing = sinf(phase) * 25.0f;
    DrawLeg(base, rad, (Vector3){ -hipX, hipY,  hipZ }, legW, legLen,  swing, col);
    DrawLeg(base, rad, (Vector3){  hipX, hipY,  hipZ }, legW, legLen, -swing, col);
    DrawLeg(base, rad, (Vector3){ -hipX, hipY, -hipZ }, legW, legLen, -swing, col);
    DrawLeg(base, rad, (Vector3){  hipX, hipY, -hipZ }, legW, legLen,  swing, col);
}

/* ============================================================
 * 各物種模型（局部座標：原點＝腳底中心，+z＝面朝方向）
 * ============================================================ */

static void DrawCowModel(Vector3 base, float rad, float phase,
                         const MobTraits *tr)
{
    Color brown = tr->bodyColor;          /* 深棕 */
    Color dark  = { 70, 50, 35, 255 };    /* 四肢/尾 */
    Color cream = { 235, 228, 215, 255 }; /* 斑紋/角 */

    DrawQuadrupedLegs(base, rad, phase, 0.62f, 0.62f, 0.17f,
                      0.30f, 0.42f, dark);

    /* 身體＋黑白斑紋（薄立方體突出體表） */
    DrawPart(base, rad, 0.0f, 0.92f, 0.0f, 0.72f, 0.62f, 1.15f, brown);
    DrawPart(base, rad,  0.365f, 0.98f,  0.25f, 0.04f, 0.30f, 0.36f, cream);
    DrawPart(base, rad, -0.365f, 0.86f, -0.15f, 0.04f, 0.26f, 0.30f, cream);
    DrawPart(base, rad,  0.10f, 1.235f, -0.30f, 0.28f, 0.03f, 0.30f, cream);

    /* 頭部＋口鼻＋鼻孔 */
    DrawPart(base, rad, 0.0f, 1.18f, 0.72f, 0.44f, 0.42f, 0.40f, brown);
    DrawPart(base, rad, 0.0f, 1.06f, 0.94f, 0.30f, 0.20f, 0.10f,
             (Color){ 165, 125, 100, 255 });
    DrawPart(base, rad, -0.07f, 1.06f, 0.995f, 0.05f, 0.05f, 0.02f, dark);
    DrawPart(base, rad,  0.07f, 1.06f, 0.995f, 0.05f, 0.05f, 0.02f, dark);

    /* 耳＋角＋眼 */
    DrawPart(base, rad, -0.26f, 1.32f, 0.64f, 0.14f, 0.08f, 0.10f, brown);
    DrawPart(base, rad,  0.26f, 1.32f, 0.64f, 0.14f, 0.08f, 0.10f, brown);
    DrawPart(base, rad, -0.16f, 1.44f, 0.68f, 0.06f, 0.10f, 0.06f, cream);
    DrawPart(base, rad,  0.16f, 1.44f, 0.68f, 0.06f, 0.10f, 0.06f, cream);
    DrawPart(base, rad, -0.15f, 1.26f, 0.925f, 0.05f, 0.05f, 0.02f,
             (Color){ 25, 20, 18, 255 });
    DrawPart(base, rad,  0.15f, 1.26f, 0.925f, 0.05f, 0.05f, 0.02f,
             (Color){ 25, 20, 18, 255 });

    /* 尾（左右小幅擺動）＋尾穗 */
    float wag = sinf(phase * 0.7f) * 0.06f;
    DrawPart(base, rad, wag, 0.88f, -0.62f, 0.06f, 0.46f, 0.06f, brown);
    DrawPart(base, rad, wag, 0.62f, -0.62f, 0.10f, 0.12f, 0.10f, dark);
}

static void DrawSheepModel(Vector3 base, float rad, float phase,
                           const MobTraits *tr)
{
    Color wool = tr->bodyColor;           /* 羊毛白 */
    Color face = { 85, 82, 78, 255 };     /* 深灰臉 */
    Color leg  = { 95, 92, 88, 255 };

    DrawQuadrupedLegs(base, rad, phase, 0.50f, 0.50f, 0.12f,
                      0.22f, 0.32f, leg);

    /* 羊毛身體：兩層錯開立方體模擬蓬鬆感 */
    DrawPart(base, rad, 0.0f, 0.82f,  0.00f, 0.66f, 0.62f, 0.98f, wool);
    DrawPart(base, rad, 0.0f, 0.88f,  0.06f, 0.70f, 0.52f, 0.86f, wool);

    /* 臉＋耳＋眼 */
    DrawPart(base, rad, 0.0f, 1.02f, 0.56f, 0.28f, 0.30f, 0.26f, face);
    DrawPart(base, rad, -0.18f, 1.06f, 0.50f, 0.10f, 0.14f, 0.05f, face);
    DrawPart(base, rad,  0.18f, 1.06f, 0.50f, 0.10f, 0.14f, 0.05f, face);
    DrawPart(base, rad, -0.08f, 1.06f, 0.70f, 0.04f, 0.04f, 0.02f,
             (Color){ 235, 235, 230, 255 });
    DrawPart(base, rad,  0.08f, 1.06f, 0.70f, 0.04f, 0.04f, 0.02f,
             (Color){ 235, 235, 230, 255 });

    /* 尾（小羊毛） */
    DrawPart(base, rad, 0.0f, 0.82f, -0.54f, 0.14f, 0.14f, 0.12f, wool);
}

static void DrawPigModel(Vector3 base, float rad, float phase,
                         const MobTraits *tr)
{
    Color pink  = tr->bodyColor;
    Color light = tr->headColor;
    Color dark  = { 170, 85, 85, 255 };

    DrawQuadrupedLegs(base, rad, phase, 0.42f, 0.42f, 0.13f,
                      0.20f, 0.30f, pink);

    /* 身體＋頭部 */
    DrawPart(base, rad, 0.0f, 0.66f, 0.0f, 0.58f, 0.50f, 0.95f, pink);
    DrawPart(base, rad, 0.0f, 0.78f, 0.56f, 0.36f, 0.34f, 0.32f, light);

    /* 鼻盤＋鼻孔 */
    DrawPart(base, rad, 0.0f, 0.72f, 0.76f, 0.20f, 0.14f, 0.08f,
             (Color){ 245, 175, 175, 255 });
    DrawPart(base, rad, -0.05f, 0.72f, 0.805f, 0.04f, 0.04f, 0.02f, dark);
    DrawPart(base, rad,  0.05f, 0.72f, 0.805f, 0.04f, 0.04f, 0.02f, dark);

    /* 耳＋眼 */
    DrawPart(base, rad, -0.14f, 0.98f, 0.50f, 0.10f, 0.12f, 0.04f, pink);
    DrawPart(base, rad,  0.14f, 0.98f, 0.50f, 0.10f, 0.12f, 0.04f, pink);
    DrawPart(base, rad, -0.11f, 0.85f, 0.725f, 0.04f, 0.04f, 0.02f,
             (Color){ 30, 22, 20, 255 });
    DrawPart(base, rad,  0.11f, 0.85f, 0.725f, 0.04f, 0.04f, 0.02f,
             (Color){ 30, 22, 20, 255 });

    /* 捲尾：三小節立方體繞成螺旋 */
    DrawPart(base, rad, 0.00f, 0.76f, -0.51f, 0.05f, 0.08f, 0.05f, pink);
    DrawPart(base, rad, 0.05f, 0.82f, -0.52f, 0.08f, 0.05f, 0.05f, pink);
    DrawPart(base, rad, 0.02f, 0.86f, -0.50f, 0.05f, 0.05f, 0.06f, pink);
}

static void DrawChickenModel(Vector3 base, float rad, float phase,
                             const MobTraits *tr)
{
    Color white = tr->bodyColor;
    Color red   = { 215, 55, 45, 255 };
    Color beak  = { 240, 165, 50, 255 };
    float swing = sinf(phase) * 20.0f;

    /* 雙腳＋腳掌（腳掌隨腿部擺動平移） */
    float th = swing * 0.01745329f;
    float fx = -0.14f*sinf(th), fz = -0.14f*cosf(th);
    DrawLeg(base, rad, (Vector3){ -0.09f, 0.28f, 0.02f },
            0.05f, 0.28f, swing, beak);
    DrawLeg(base, rad, (Vector3){  0.09f, 0.28f, 0.02f },
            0.05f, 0.28f, -swing, beak);
    DrawPart(base, rad, -0.09f + fx, 0.02f, 0.02f + fz + 0.03f,
             0.08f, 0.04f, 0.12f, beak);
    DrawPart(base, rad,  0.09f + fx, 0.02f, 0.02f + fz + 0.03f,
             0.08f, 0.04f, 0.12f, beak);

    /* 身體＋頭部 */
    DrawPart(base, rad, 0.0f, 0.42f, 0.0f, 0.34f, 0.34f, 0.44f, white);
    DrawPart(base, rad, 0.0f, 0.68f, 0.20f, 0.22f, 0.22f, 0.20f, white);

    /* 喙＋肉冠＋肉垂＋眼 */
    DrawPart(base, rad, 0.0f, 0.66f, 0.33f, 0.08f, 0.07f, 0.08f, beak);
    DrawPart(base, rad, 0.0f, 0.83f, 0.18f, 0.06f, 0.08f, 0.14f, red);
    DrawPart(base, rad, 0.0f, 0.57f, 0.28f, 0.05f, 0.07f, 0.04f, red);
    DrawPart(base, rad, -0.115f, 0.72f, 0.24f, 0.03f, 0.03f, 0.02f,
             (Color){ 25, 20, 18, 255 });
    DrawPart(base, rad,  0.115f, 0.72f, 0.24f, 0.03f, 0.03f, 0.02f,
             (Color){ 25, 20, 18, 255 });

    /* 翅（行走時微微扇動）＋尾 */
    float flap = sinf(phase) * 0.015f;
    DrawPart(base, rad, -0.19f, 0.44f + flap, -0.02f,
             0.05f, 0.24f, 0.30f, (Color){ 232, 232, 225, 255 });
    DrawPart(base, rad,  0.19f, 0.44f - flap, -0.02f,
             0.05f, 0.24f, 0.30f, (Color){ 232, 232, 225, 255 });
    DrawPart(base, rad, 0.0f, 0.58f, -0.25f, 0.16f, 0.16f, 0.10f, white);
}

void Mobs_Draw(const MobSystem *sys)
{
    EnsureCubeModel();

    for (int i = 0; i < sys->count; i++) {
        const Mob *m = &sys->mobs[i];
        const MobTraits *tr = &mobTraits[m->type];

        /* 受擊紅閃：體色朝紅色偏移（隨剩餘時間淡出） */
        MobTraits drawTraits = *tr;
        if (m->hurtTimer > 0.0f) {
            float k = fminf(1.0f, m->hurtTimer / MOBS_HURT_TIME) * 0.75f;
            Color hurt = { 230, 50, 40, 255 };
            drawTraits.bodyColor = ColorLerp(tr->bodyColor, hurt, k);
            drawTraits.headColor = ColorLerp(tr->headColor, hurt, k);
        }

        Vector3 pos = m->body.pos;
        float rad = m->yaw * 0.01745329f;
        /* 行走時身體微微起伏 */
        if (m->walking)
            pos.y += fabsf(sinf(m->walkPhase)) * 0.025f;

        switch (m->type) {
            case MOB_COW:     DrawCowModel(pos, rad, m->walkPhase, &drawTraits); break;
            case MOB_SHEEP:   DrawSheepModel(pos, rad, m->walkPhase, &drawTraits); break;
            case MOB_PIG:     DrawPigModel(pos, rad, m->walkPhase, &drawTraits); break;
            case MOB_CHICKEN: DrawChickenModel(pos, rad, m->walkPhase, &drawTraits); break;
            default: break;
        }

        /* 愛心粒子：頭頂上方上浮＋淡出（餵食反饋） */
        if (m->heartTimer > 0.0f) {
            float t = 1.0f - m->heartTimer / MOBS_HEART_TIME;  /* 0->1 */
            float alpha = (1.0f - t) * 220.0f;
            Color heart = (Color){ 235, 60, 90, (u8)alpha };
            float rise = t * 1.2f;
            for (int k = 0; k < 3; k++) {
                float phase = t * 6.28318f + (float)k * 2.0944f;
                DrawCube((Vector3){ pos.x + sinf(phase) * 0.25f,
                                    pos.y + tr->height + 0.4f + rise,
                                    pos.z + cosf(phase) * 0.25f },
                         0.12f, 0.12f, 0.12f, heart);
            }
        }
    }
}

int Mobs_Raycast(const MobSystem *sys, Vector3 origin, Vector3 dir,
                 float maxDist, float *tOut)
{
    int best = -1;
    float bestT = maxDist;

    for (int i = 0; i < sys->count; i++) {
        Vector3 center, half;
        MobAabb(&sys->mobs[i], &center, &half);
        float t;
        if (RayAabb(origin, dir, center, half, maxDist, &t)) {
            if (t < bestT) { bestT = t; best = i; }
        }
    }
    if (best >= 0 && tOut) *tOut = bestT;
    return best;
}

void Mobs_Feed(MobSystem *sys, int index)
{
    if (index < 0 || index >= sys->count) return;
    Mob *m = &sys->mobs[index];
    m->heartTimer = MOBS_HEART_TIME;
    Audio_PlayAnimal(mobTraits[m->type].sound);
}

void Mobs_Damage(MobSystem *sys, int index, float dmg, Inventory *inv)
{
    if (index < 0 || index >= sys->count) return;
    Mob *m = &sys->mobs[index];
    const MobTraits *tr = &mobTraits[m->type];

    m->health -= dmg;
    m->hurtTimer = MOBS_HURT_TIME;
    Audio_PlayAnimal(tr->sound);   /* 痛叫（與餵食同叫聲） */

    if (m->health <= 0.0f)
        Mobs_Kill(sys, index, inv);
}

void Mobs_Kill(MobSystem *sys, int index, Inventory *inv)
{
    if (index < 0 || index >= sys->count) return;
    Mob *m = &sys->mobs[index];
    const MobTraits *tr = &mobTraits[m->type];

    /* 掉落物收入物品欄（inv 為 NULL 時丟棄） */
    if (inv && tr->drop != BLOCK_AIR) {
        for (int k = 0; k < tr->dropCount; k++)
            Inv_AddBlock(inv, tr->drop);
    }

    /* 移除：與最後一隻交換再縮減計數（呼叫端索引因此失效） */
    sys->mobs[index] = sys->mobs[sys->count - 1];
    sys->count--;
}

float Mobs_HealthFrac(const MobSystem *sys, int index)
{
    if (index < 0 || index >= sys->count) return 0.0f;
    const Mob *m = &sys->mobs[index];
    float max = mobTraits[m->type].maxHealth;
    if (max <= 0.0f) return 0.0f;
    return fminf(1.0f, m->health / max);
}

void Mobs_HitByArrow(MobSystem *sys, int index, float dmg, Inventory *inv)
{
    Mobs_Damage(sys, index, dmg, inv);
}