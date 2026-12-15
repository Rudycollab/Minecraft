/*
 * rendering.c - chunk mesh 渲染實作（feat/rendering）
 *
 * 設計：
 *   - 每 chunk 兩份 mesh：不透明（一般方塊）與水（alpha 混合、雙面）
 *   - 面剔除：只輸出外露 faces（相鄰為 AIR 或「不同 id」的透明方塊）
 *   - 每面定向明暗：上 1.0／下 0.5／南北 0.8／東西 0.6
 *   - 非索引三角形陣列（indices = NULL）：DrawMesh 走 rlDrawVertexArray
 *     路徑，避開 65535 索引上限
 *   - 預設 shader：finalColor = texelColor*colDiffuse*fragColor，
 *     內建白色貼圖 -> 無 texcoords 時頂點色直接生效
 *   - 髒標記：方塊變動後只重建受影響的 chunk（含邊界相鄰 chunk）
 */
#include "rendering.h"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <stddef.h>

/* ============================================================
 * 面明暗係數（Minecraft 風格定向光照）
 * ============================================================ */
#define SHADE_TOP    1.00f
#define SHADE_BOTTOM 0.50f
#define SHADE_Z      0.80f   /* 南北面（±z） */
#define SHADE_X      0.60f   /* 東西面（±x） */

/* 相鄰面是否外露：Neighbor 為 AIR，或「不同 id」的透明方塊 */
static bool FaceExposed(u8 self, u8 neighbor)
{
    if (neighbor == BLOCK_AIR) return true;
    return Blocks_GetDef(neighbor)->transparent && neighbor != self;
}

/* 套明暗係數（alpha 不變） */
static Color ShadeColor(Color c, float f)
{
    return (Color){
        (unsigned char)(c.r * f),
        (unsigned char)(c.g * f),
        (unsigned char)(c.b * f),
        c.a
    };
}

/* ============================================================
 * Mesh 建構緩衝：動態頂點／顏色陣列（非索引）
 * ============================================================ */
typedef struct MeshBuf {
    float *verts;           /* 每頂點 xyz */
    unsigned char *colors;  /* 每頂點 rgba */
    int count;              /* 頂點數 */
    int cap;                /* 容量（頂點數） */
} MeshBuf;

static void MeshBuf_Init(MeshBuf *b)
{
    b->verts = NULL;
    b->colors = NULL;
    b->count = 0;
    b->cap = 0;
}

static void MeshBuf_Free(MeshBuf *b)
{
    MemFree(b->verts);
    MemFree(b->colors);
    MeshBuf_Init(b);
}

/* 加入一個 quad（順時針外視逆時針 v[0..3]，展開成 2 三角形 6 頂點） */
static void MeshBuf_AddQuad(MeshBuf *b, const Vector3 *v, Color col)
{
    if (b->count + 6 > b->cap) {
        int newCap = (b->cap > 0) ? b->cap * 2 : 1024;
        while (newCap < b->count + 6) newCap *= 2;
        float *nv = MemRealloc(b->verts, (size_t)newCap * 3 * sizeof(float));
        unsigned char *nc = MemRealloc(b->colors, (size_t)newCap * 4);
        if (!nv || !nc) {
            /* 配置失敗：保留原有緩衝與容量，放棄此 quad（呼叫端稍後重試） */
            MemFree(nv);
            MemFree(nc);
            return;
        }
        b->verts = nv;
        b->colors = nc;
        b->cap = newCap;
    }

    static const int tri[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) {
        const Vector3 *p = &v[tri[i]];
        b->verts[b->count * 3 + 0] = p->x;
        b->verts[b->count * 3 + 1] = p->y;
        b->verts[b->count * 3 + 2] = p->z;
        b->colors[b->count * 4 + 0] = col.r;
        b->colors[b->count * 4 + 1] = col.g;
        b->colors[b->count * 4 + 2] = col.b;
        b->colors[b->count * 4 + 3] = col.a;
        b->count++;
    }
}

/* ============================================================
 * Chunk 條目：兩份 mesh（不透明／水）
 * ============================================================ */
#define MESH_OPAQUE 0
#define MESH_WATER  1
#define MESH_COUNT  2

typedef struct ChunkEntry {
    int cx, cz;                 /* chunk 座標 */
    bool dirty;                 /* 需重建 */
    bool built[MESH_COUNT];     /* 該份 mesh 是否已建好 */
    Mesh mesh[MESH_COUNT];
} ChunkEntry;

struct Rendering {
    ChunkEntry *entries;
    int count;
    int cap;
    Material material;          /* 預設材質（建立時載入、銷毀時卸載） */
};

/* floor 除法：負座標也能取得正確 chunk 座標 */
static int ChunkCoordOf(int v)
{
    int c = v / MC_CHUNK_SIZE;
    if (v % MC_CHUNK_SIZE < 0) c--;
    return c;
}

/* 在 BlockWorld 中找 chunk 索引；找不到回傳 -1 */
static int FindChunkIndex(const BlockWorld *world, int cx, int cz)
{
    int count = BlockWorld_ChunkCount(world);
    for (int i = 0; i < count; i++) {
        int ccx, ccz;
        BlockWorld_ChunkCoord(world, i, &ccx, &ccz);
        if (ccx == cx && ccz == cz) return i;
    }
    return -1;
}

/* 尋找（必要時建立）chunk 條目 */
static ChunkEntry *FindEntry(Rendering *r, int cx, int cz, bool create)
{
    for (int i = 0; i < r->count; i++) {
        if (r->entries[i].cx == cx && r->entries[i].cz == cz)
            return &r->entries[i];
    }
    if (!create) return NULL;

    if (r->count == r->cap) {
        int newCap = (r->cap > 0) ? r->cap * 2 : 16;
        ChunkEntry *ne = MemRealloc(r->entries, (size_t)newCap * sizeof(ChunkEntry));
        if (!ne) return NULL;
        r->entries = ne;
        r->cap = newCap;
    }
    ChunkEntry *e = &r->entries[r->count++];
    e->cx = cx;
    e->cz = cz;
    e->dirty = false;
    e->built[MESH_OPAQUE] = false;
    e->built[MESH_WATER] = false;
    e->mesh[MESH_OPAQUE] = (Mesh){ 0 };
    e->mesh[MESH_WATER] = (Mesh){ 0 };
    return e;
}

/* ============================================================
 * 建立 / 銷毀
 * ============================================================ */
Rendering *Rendering_Create(void)
{
    Rendering *r = MemAlloc(sizeof(Rendering));
    if (!r) return NULL;
    r->entries = NULL;
    r->count = 0;
    r->cap = 0;
    r->material = LoadMaterialDefault();
    return r;
}

static void ChunkEntry_FreeMeshes(ChunkEntry *e)
{
    for (int i = 0; i < MESH_COUNT; i++) {
        if (e->built[i]) {
            UnloadMesh(e->mesh[i]);
            e->built[i] = false;
        }
    }
}

void Rendering_Destroy(Rendering *r)
{
    if (!r) return;
    for (int i = 0; i < r->count; i++)
        ChunkEntry_FreeMeshes(&r->entries[i]);
    MemFree(r->entries);
    UnloadMaterial(r->material);
    MemFree(r);
}

/* ============================================================
 * 重建
 * ============================================================ */

/* 由目前方塊資料重建單一 chunk 的兩份 mesh */
static void RebuildChunk(ChunkEntry *e, const BlockWorld *world)
{
    MeshBuf bufs[MESH_COUNT];
    for (int i = 0; i < MESH_COUNT; i++) MeshBuf_Init(&bufs[i]);

    int ci = FindChunkIndex(world, e->cx, e->cz);
    if (ci >= 0) {
        const Chunk *chunk = BlockWorld_Chunk(world, ci);
        int baseX = e->cx * MC_CHUNK_SIZE;
        int baseZ = e->cz * MC_CHUNK_SIZE;
        Vector3 v[4];

        for (int y = 0; y < MC_CHUNK_HEIGHT; y++) {
            for (int lz = 0; lz < MC_CHUNK_SIZE; lz++) {
                for (int lx = 0; lx < MC_CHUNK_SIZE; lx++) {
                    u8 id = Chunk_Get(chunk, lx, y, lz);
                    if (id == BLOCK_AIR) continue;

                    int x = baseX + lx;
                    int z = baseZ + lz;
                    Color col = Blocks_GetDef(id)->color;
                    /* 水進水 mesh（混合），其餘進不透明 mesh */
                    MeshBuf *b = (id == BLOCK_WATER)
                               ? &bufs[MESH_WATER] : &bufs[MESH_OPAQUE];

                    /* 上（+y） */
                    if (FaceExposed(id, BlockWorld_Get(world, x, y + 1, z))) {
                        v[0] = (Vector3){ x,     y + 1, z     };
                        v[1] = (Vector3){ x,     y + 1, z + 1 };
                        v[2] = (Vector3){ x + 1, y + 1, z + 1 };
                        v[3] = (Vector3){ x + 1, y + 1, z     };
                        MeshBuf_AddQuad(b, v, ShadeColor(col, SHADE_TOP));
                    }
                    /* 下（-y） */
                    if (FaceExposed(id, BlockWorld_Get(world, x, y - 1, z))) {
                        v[0] = (Vector3){ x,     y, z     };
                        v[1] = (Vector3){ x + 1, y, z     };
                        v[2] = (Vector3){ x + 1, y, z + 1 };
                        v[3] = (Vector3){ x,     y, z + 1 };
                        MeshBuf_AddQuad(b, v, ShadeColor(col, SHADE_BOTTOM));
                    }
                    /* 北（-z） */
                    if (FaceExposed(id, BlockWorld_Get(world, x, y, z - 1))) {
                        v[0] = (Vector3){ x + 1, y,     z     };
                        v[1] = (Vector3){ x,     y,     z     };
                        v[2] = (Vector3){ x,     y + 1, z     };
                        v[3] = (Vector3){ x + 1, y + 1, z     };
                        MeshBuf_AddQuad(b, v, ShadeColor(col, SHADE_Z));
                    }
                    /* 南（+z） */
                    if (FaceExposed(id, BlockWorld_Get(world, x, y, z + 1))) {
                        v[0] = (Vector3){ x,     y,     z + 1 };
                        v[1] = (Vector3){ x + 1, y,     z + 1 };
                        v[2] = (Vector3){ x + 1, y + 1, z + 1 };
                        v[3] = (Vector3){ x,     y + 1, z + 1 };
                        MeshBuf_AddQuad(b, v, ShadeColor(col, SHADE_Z));
                    }
                    /* 西（-x） */
                    if (FaceExposed(id, BlockWorld_Get(world, x - 1, y, z))) {
                        v[0] = (Vector3){ x, y,     z     };
                        v[1] = (Vector3){ x, y,     z + 1 };
                        v[2] = (Vector3){ x, y + 1, z + 1 };
                        v[3] = (Vector3){ x, y + 1, z     };
                        MeshBuf_AddQuad(b, v, ShadeColor(col, SHADE_X));
                    }
                    /* 東（+x） */
                    if (FaceExposed(id, BlockWorld_Get(world, x + 1, y, z))) {
                        v[0] = (Vector3){ x + 1, y,     z + 1 };
                        v[1] = (Vector3){ x + 1, y,     z     };
                        v[2] = (Vector3){ x + 1, y + 1, z     };
                        v[3] = (Vector3){ x + 1, y + 1, z + 1 };
                        MeshBuf_AddQuad(b, v, ShadeColor(col, SHADE_X));
                    }
                }
            }
        }
    }

    /* 緩衝移交 Mesh（擁有權轉讓；UnloadMesh 負責釋放） */
    for (int i = 0; i < MESH_COUNT; i++) {
        if (e->built[i]) {
            UnloadMesh(e->mesh[i]);
            e->built[i] = false;
        }
        if (bufs[i].count > 0) {
            Mesh m = { 0 };
            m.vertexCount = bufs[i].count;
            m.triangleCount = bufs[i].count / 3;
            m.vertices = bufs[i].verts;
            m.colors = bufs[i].colors;
            UploadMesh(&m, false);
            e->mesh[i] = m;
            e->built[i] = true;
        } else {
            MeshBuf_Free(&bufs[i]);
        }
    }
    e->dirty = false;
}

/* 重建所有已載入 chunk（世界生成／載入後呼叫） */
void Rendering_RebuildAll(Rendering *r, const BlockWorld *world)
{
    int count = BlockWorld_ChunkCount(world);
    for (int i = 0; i < count; i++) {
        int cx, cz;
        BlockWorld_ChunkCoord(world, i, &cx, &cz);
        ChunkEntry *e = FindEntry(r, cx, cz, true);
        if (e) e->dirty = true;
    }
    Rendering_Update(r, world);
}

/* 標記 (x, z) 所在 chunk 需重建；位於 chunk 邊界時，
 * 相鄰 chunk 的邊界面也受此次變動影響，一併標記 */
void Rendering_MarkDirty(Rendering *r, int x, int z)
{
    int cx = ChunkCoordOf(x);
    int cz = ChunkCoordOf(z);

    ChunkEntry *e = FindEntry(r, cx, cz, true);
    if (!e) return;
    e->dirty = true;

    int lx = x - cx * MC_CHUNK_SIZE;
    int lz = z - cz * MC_CHUNK_SIZE;
    if (lx == 0) {
        ChunkEntry *n = FindEntry(r, cx - 1, cz, true);
        if (n) n->dirty = true;
    } else if (lx == MC_CHUNK_SIZE - 1) {
        ChunkEntry *n = FindEntry(r, cx + 1, cz, true);
        if (n) n->dirty = true;
    }
    if (lz == 0) {
        ChunkEntry *n = FindEntry(r, cx, cz - 1, true);
        if (n) n->dirty = true;
    } else if (lz == MC_CHUNK_SIZE - 1) {
        ChunkEntry *n = FindEntry(r, cx, cz + 1, true);
        if (n) n->dirty = true;
    }
}

/* 重建所有髒 chunk（繪製前每幀呼叫一次） */
void Rendering_Update(Rendering *r, const BlockWorld *world)
{
    for (int i = 0; i < r->count; i++) {
        if (r->entries[i].dirty)
            RebuildChunk(&r->entries[i], world);
    }
}

/* ============================================================
 * 繪製：先不透明、後水（alpha 混合＋雙面）
 * ============================================================ */
void Rendering_Draw(Rendering *r)
{
    /* 不透明通道 */
    for (int i = 0; i < r->count; i++) {
        ChunkEntry *e = &r->entries[i];
        if (e->built[MESH_OPAQUE])
            DrawMesh(e->mesh[MESH_OPAQUE], r->material, MatrixIdentity());
    }

    /* 水通道：alpha 混合；關閉背面剔除讓水下、水面皆可見 */
    BeginBlendMode(BLEND_ALPHA);
    rlDisableBackfaceCulling();
    for (int i = 0; i < r->count; i++) {
        ChunkEntry *e = &r->entries[i];
        if (e->built[MESH_WATER])
            DrawMesh(e->mesh[MESH_WATER], r->material, MatrixIdentity());
    }
    rlEnableBackfaceCulling();
    EndBlendMode();
}