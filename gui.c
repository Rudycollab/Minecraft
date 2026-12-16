/*
 * gui.c - 圖形介面實作（feat/gui）
 *
 * 實作要點：
 *   - 字型：LoadFontEx 載入 external/fonts/ui.ttf（Noto Sans TC 子集）；
 *     相對路徑失敗時（例如從終端機啟動、工作目錄不同）改以「exe 所在
 *     目錄＋相對路徑」重試；仍失敗才退回 GetFontDefault()（豆腐字）。
 *   - HUD：快捷列（顯示各指派種類的背包數量）、狀態列（含玩家座標）、
 *     十字準星，全部以 UI 字型繪製。
 *   - 選單：主選單（開始／結束）與暫停選單（繼續／存檔並離開／不存檔離開），
 *     以矩形按鈕偵測滑鼠懸停與左鍵點擊。
 *   - 背包畫面：數量 >0 的方塊種類清單；點擊拿起、再點快捷列格子指派。
 *
 * 依賴方向：core -> gui -> blocks/player（只讀）。
 */

/* -std=c11（嚴格 ISO C）下 glibc 隱藏 POSIX 宣告，
 * 需先啟用 _POSIX_C_SOURCE 才能使用 readlink()（Linux 取得 exe 路徑） */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "gui.h"
#include "ui_codepoints.h"
#include "craft.h"
#include "raylib.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
/* 不引入 windows.h：其 Rectangle／CloseWindow／ShowCursor／DrawTextEx
 * 與 raylib 同名符號衝突。此處只需 GetModuleFileNameA()，直接宣告原型 */
__declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void *, char *, unsigned long);
#else
#include <unistd.h>
#endif

/* ============================================================
 * 字型與文字工具
 * ============================================================ */

static Font guiFont;      /* 實際使用字型（載入失敗時為預設字型） */
static bool guiFontLoaded; /* guiFont 是否為外部載入（ unload 判斷用） */

/* 取得執行檔所在目錄（含結尾分隔符，如 "C:\game\" 或 "/home/rudy/game/"）；
 * 失敗回傳 0。用於相對路徑找不到檔案時，改以 exe 位置重試。 */
static int Gui_ExeDirectory(char *out, int capacity)
{
    char path[4096];
    char sep;
#ifdef _WIN32
    unsigned long len = GetModuleFileNameA(NULL, path, (unsigned long)sizeof(path));
    if (len == 0 || len >= sizeof(path)) return 0;
    sep = '\\';
#else
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len <= 0) return 0;
    path[len] = '\0';
    sep = '/';
#endif
    char *slash = strrchr(path, sep);
    if (slash == NULL) return 0;
    if ((int)(slash - path + 1) >= capacity) return 0;
    memcpy(out, path, (size_t)(slash - path + 1)); /* 含分隔符 */
    out[slash - path + 1] = '\0';
    return 1;
}

void Gui_LoadFont(const char *path)
{
    /* 注意：LoadFont() 只載入預設 ASCII 字符集（95 字形），
     * 中文會變成 "?"；必須用 LoadFontEx() 明確傳入 UI 碼位表 */
    guiFont = LoadFontEx(path, 64, UI_CODEPOINTS, UI_CODEPOINT_COUNT);
    guiFontLoaded = (guiFont.texture.id > 0);
    if (!guiFontLoaded) {
        /* 相對路徑依存工作目錄：從終端機／shortcut 啟動時工作目錄
         * 可能不是 exe 所在資料夾，改以「exe 目錄＋相對路徑」重試 */
        char dir[4096];
        char full[5120];
        if (Gui_ExeDirectory(dir, (int)sizeof(dir))) {
            snprintf(full, sizeof(full), "%s%s", dir, path);
            guiFont = LoadFontEx(full, 64, UI_CODEPOINTS, UI_CODEPOINT_COUNT);
            guiFontLoaded = (guiFont.texture.id > 0);
            if (guiFontLoaded) path = full;
        }
    }
    if (!guiFontLoaded) {
        TraceLog(LOG_WARNING, "UI 字型載入失敗，改用預設字型：%s", path);
        guiFont = GetFontDefault();
    } else {
        TraceLog(LOG_INFO, "UI 字型已載入：%s", path);
    }
}

void Gui_UnloadFont(void)
{
    if (guiFontLoaded) UnloadFont(guiFont);
    guiFontLoaded = false;
}

/* 以 UI 字型繪製文字（position 為左上角） */
static void Gui_Text(const char *text, int x, int y, int size, Color color)
{
    DrawTextEx(guiFont, text, (Vector2){ (float)x, (float)y },
               (float)size, 1.0f, color);
}

/* UI 字型文字像素寬度 */
static int Gui_TextWidth(const char *text, int size)
{
    return (int)MeasureTextEx(guiFont, text, (float)size, 1.0f).x;
}

/* 置中繪製文字 */
static void Gui_TextCenter(const char *text, int cx, int y, int size, Color color)
{
    Gui_Text(text, cx - Gui_TextWidth(text, size) / 2, y, size, color);
}

/* 方塊／物品的中文名（HUD、背包、合成選單標籤共用；
 * 涵蓋全部 BlockID，未知 ID 回傳 NULL） */
static const char *ItemLabel(BlockID id)
{
    switch (id) {
    case BLOCK_AIR:            return "空氣";
    case BLOCK_STONE:          return "石頭";
    case BLOCK_GRASS:          return "草地";
    case BLOCK_DIRT:           return "泥土";
    case BLOCK_SAND:           return "沙子";
    case BLOCK_WOOD:           return "木頭";
    case BLOCK_LEAVES:         return "樹葉";
    case BLOCK_WATER:          return "水";
    case BLOCK_LAVA:           return "岩漿";
    case BLOCK_BEDROCK:        return "基岩";
    case BLOCK_WOOL:           return "羊毛";
    case BLOCK_BEEF:           return "牛肉";
    case BLOCK_PORK:           return "豬肉";
    case BLOCK_FEATHER:        return "羽毛";
    case BLOCK_COAL_ORE:       return "煤礦";
    case BLOCK_IRON_ORE:       return "鐵礦";
    case BLOCK_GOLD_ORE:       return "金礦";
    case BLOCK_DIAMOND_ORE:    return "鑽石礦";
    case BLOCK_CRAFTING_TABLE: return "工作檯";
    case BLOCK_FURNACE:        return "熔爐";
    case BLOCK_TORCH:          return "火把";
    case BLOCK_STICK:          return "木棒";
    case BLOCK_COAL:           return "煤炭";
    case BLOCK_IRON_INGOT:     return "鐵錠";
    case BLOCK_GOLD_INGOT:     return "金錠";
    case BLOCK_DIAMOND:        return "鑽石";
    case BLOCK_COOKED_BEEF:    return "烤牛肉";
    case BLOCK_COOKED_PORK:    return "烤豬肉";
    case BLOCK_WOODEN_PICKAXE: return "木鎬";
    case BLOCK_STONE_PICKAXE:  return "石鎬";
    case BLOCK_IRON_PICKAXE:   return "鐵鎬";
    case BLOCK_WOODEN_SHOVEL:  return "木鏟";
    case BLOCK_STONE_SHOVEL:   return "石鏟";
    case BLOCK_IRON_SHOVEL:    return "鐵鏟";
    case BLOCK_COBBLESTONE:    return "圓石";
    case BLOCK_OBSIDIAN:       return "黑曜石";
    default:                   return NULL;
    }
}

/* ============================================================
 * 按鈕
 * ============================================================ */

typedef struct GuiButton {
    Rectangle rect;
    const char *label;
    int fontSize;
} GuiButton;

/* 繪製按鈕並回傳是否被左鍵點擊 */
static bool Gui_Button(GuiButton b)
{
    bool hover = CheckCollisionPointRec(GetMousePosition(), b.rect);

    Color bg = hover ? (Color){ 180, 180, 180, 220 }
                     : (Color){ 90, 90, 90, 220 };
    DrawRectangleRec(b.rect, bg);
    DrawRectangleLinesEx(b.rect, 2.0f, hover ? WHITE : (Color){ 200, 200, 200, 255 });

    Color fg = hover ? BLACK : RAYWHITE;
    int tw = Gui_TextWidth(b.label, b.fontSize);
    Gui_Text(b.label,
             (int)(b.rect.x + (b.rect.width - tw) / 2),
             (int)(b.rect.y + (b.rect.height - b.fontSize) / 2 - 2),
             b.fontSize, fg);

    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

/* ============================================================
 * HUD
 * ============================================================ */

/* 副手道具圖示（feat/tools）：字型子集無對應字，以 raylib 圖形繪製 */
static void DrawToolIcon(OffHandTool tool, int x, int y, int size)
{
    /* 底框 */
    DrawRectangle(x, y, size, size, (Color){ 0, 0, 0, 150 });
    DrawRectangleLines(x, y, size, size, (Color){ 120, 120, 120, 255 });

    const int cx = x + size / 2;
    const int cy = y + size / 2;
    const Color wood  = (Color){ 139,  90,  43, 255 }; /* 木柄 */
    const Color metal = (Color){ 200, 200, 210, 255 }; /* 金屬 */
    const Color stringC = (Color){ 235, 235, 235, 255 }; /* 弓弦 */

    switch (tool) {
        case TOOL_PICKAXE:
            /* 木柄：左下→右上斜線 */
            DrawLine(x + 8, y + size - 8, cx + 4, cy - 4, wood);
            /* 鎬頭：頂部兩段折弧 */
            DrawLine(cx - 8, cy - 8, cx + 10, cy - 2, metal);
            DrawLine(cx + 10, cy - 2, cx + 6, cy + 6, metal);
            break;
        case TOOL_BUCKET:
            /* 桶身：上寬下窄（兩斜邊＋底＋桶緣） */
            DrawLine(cx - 9, cy - 8, cx - 6, cy + 9, metal);
            DrawLine(cx + 9, cy - 8, cx + 6, cy + 9, metal);
            DrawLine(cx - 6, cy + 9, cx + 6, cy + 9, metal);
            DrawLine(cx - 9, cy - 8, cx + 9, cy - 8, metal);
            /* 提手：頂部兩段弧 */
            DrawLine(cx - 9, cy - 8, cx, cy - 13, metal);
            DrawLine(cx, cy - 13, cx + 9, cy - 8, metal);
            break;
        case TOOL_BOW:
            /* 弓身：左側兩段弧 */
            DrawLine(cx - 2, cy - 12, cx - 10, cy, wood);
            DrawLine(cx - 10, cy, cx - 2, cy + 12, wood);
            /* 弓弦：直線 */
            DrawLine(cx - 2, cy - 12, cx - 2, cy + 12, stringC);
            break;
        case TOOL_KNIFE:
            /* 刀刃：三角形 */
            DrawTriangle((Vector2){ cx - 2, cy - 12 },
                         (Vector2){ cx + 8, cy + 2 },
                         (Vector2){ cx - 2, cy + 2 }, metal);
            /* 刀柄：矩形 */
            DrawRectangle(cx - 10, cy + 2, 8, 10, wood);
            break;
        default:
            break;
    }
}

/* ============================================================
 * 生命圖示（feat/health）：像素心＋氣泡
 * ============================================================ */

/* 像素心：7x6 格陣列，scale 倍縮放；fill 0=空灰、0.5=左紅右灰、1=全紅 */
static void DrawHeart(int x, int y, int scale, float fill)
{
    static const int pat[6][7] = {
        { 0, 1, 1, 0, 1, 1, 0 },
        { 1, 1, 1, 1, 1, 1, 1 },
        { 1, 1, 1, 1, 1, 1, 1 },
        { 0, 1, 1, 1, 1, 1, 0 },
        { 0, 0, 1, 1, 1, 0, 0 },
        { 0, 0, 0, 1, 0, 0, 0 },
    };
    const Color red  = (Color){ 230, 40, 40, 255 };
    const Color dark = (Color){ 55, 55, 55, 220 };
    int halfX = x + 7 * scale / 2;
    for (int r = 0; r < 6; r++) {
        for (int c = 0; c < 7; c++) {
            if (!pat[r][c]) continue;
            Color col;
            if (fill >= 1.0f)      col = red;
            else if (fill <= 0.0f) col = dark;
            else col = (x + c * scale < halfX) ? red : dark;
            DrawRectangle(x + c * scale, y + r * scale, scale, scale, col);
        }
    }
}

/* 氣泡：圓形＋高光（feat/health） */
static void DrawBubble(int cx, int cy, int r)
{
    DrawCircle(cx, cy, r, (Color){ 90, 170, 255, 235 });
    DrawCircle(cx - r / 3, cy - r / 3, r / 3, (Color){ 225, 240, 255, 255 });
}

void Gui_DrawHud(const GuiHudData *data)
{
    /* 以實際螢幕尺寸繪製，修正全螢幕／最大化時 HUD 偏移 */
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();

    /* ---- 快捷列 ---- */
    int slotSize = 44;
    const int gap  = 4;
    int totalW = INV_SLOT_COUNT * slotSize + (INV_SLOT_COUNT - 1) * gap;
    /* 寬度夾限：視窗過窄時等比例縮小槽寬，讓快捷列完整留在螢幕內
     * （最小 12px；否則 startX 為負、左側槽與選取框會繪製到螢幕外） */
    if (totalW > sw - 16) {
        slotSize = (sw - 16 - (INV_SLOT_COUNT - 1) * gap) / INV_SLOT_COUNT;
        if (slotSize < 12) slotSize = 12;
        totalW = INV_SLOT_COUNT * slotSize + (INV_SLOT_COUNT - 1) * gap;
    }
    const int startX = (sw - totalW) / 2;
    const int barY   = sh - slotSize - 14;

    for (int i = 0; i < INV_SLOT_COUNT; i++) {
        int x = startX + i * (slotSize + gap);
        DrawRectangle(x, barY, slotSize, slotSize, (Color){ 0, 0, 0, 150 });
        /* 指派種類恆顯示方塊色（存量歸零也保留，僅無法放置）；
         * 基岩不顯示 */
        BlockID sid = data->inv->slots[i];
        int cnt = (sid != BLOCK_AIR)
                ? Backpack_Count(data->bp, sid) : 0;
        if (sid != BLOCK_AIR && sid != BLOCK_BEDROCK) {
            DrawRectangle(x + 6, barY + 6, slotSize - 12, slotSize - 12,
                          Blocks_Color(sid));
            /* 背包數量恆顯示於右下角（含 0 與 1） */
            char buf[12];
            snprintf(buf, sizeof(buf), "%d", cnt);
            Gui_Text(buf, x + slotSize - Gui_TextWidth(buf, 12) - 2,
                     barY + slotSize - 18, 12, WHITE);
        }
        Gui_Text(TextFormat("%d", i + 1), x + 3, barY + 2, 12,
                 (Color){ 220, 220, 220, 255 });
        if (i == data->inv->selected)
            DrawRectangleLines(x - 2, barY - 2, slotSize + 4, slotSize + 4,
                               YELLOW);
    }

    /* 目前選取方塊名稱（有指派即顯示；基岩不顯示） */
    BlockID selId = Inv_SelectedBlock(data->inv);
    if (selId != BLOCK_AIR && selId != BLOCK_BEDROCK)
        Gui_Text(ItemLabel(selId), startX, barY - 26, 18, RAYWHITE);

    /* ---- 生命與氧氣（feat/health）：快捷列上方 ---- */
    const Player *hp = data->player;
    /* 心：10 顆、每顆 2 點生命；滿／半／空 */
    const int heartScale = 2;
    const int heartW = 7 * heartScale;
    const int heartY = barY - 48;
    for (int i = 0; i < 10; i++) {
        float hpv = hp->health - i * 2.0f;
        float fill = hpv >= 2.0f ? 1.0f : (hpv >= 1.0f ? 0.5f : 0.0f);
        DrawHeart(startX + i * (heartW + 2), heartY, heartScale, fill);
    }
    /* 氣泡：氧氣未滿時顯示（Minecraft 風格：滿氧不顯示） */
    if (hp->air < MC_PLAYER_MAX_AIR - 0.01f) {
        int bubbles = (int)hp->air;   /* 無條件捨入：剩餘完整氣泡數 */
        if (bubbles > 10) bubbles = 10;
        for (int i = 0; i < bubbles; i++)
            DrawBubble(startX + 5 + i * 14, barY - 62, 5);
    }

    /* ---- 狀態列 ---- */
    const int barH = 30;
    DrawRectangle(0, 0, sw, barH, (Color){ 0, 0, 0, 140 });
    const Player *p = data->player;
    Gui_Text(TextFormat(MC_NAME " v%s  |  FPS: %d  |  座標: %.0f %.0f %.0f",
                        MC_VERSION, data->fps,
                        p->body.pos.x, p->body.pos.y, p->body.pos.z),
             8, (barH - 16) / 2, 16, RAYWHITE);

    /* 吃肉跑速加成剩餘秒數（僅加成期間顯示；ASCII 文字避免字型缺字） */
    if (p->speedTimer > 0.0f) {
        char boost[24];
        snprintf(boost, sizeof(boost), "BOOST %.0fs", p->speedTimer);
        int bw = Gui_TextWidth(boost, 16);
        Gui_Text(boost, sw - bw - 8, (barH - 16) / 2, 16,
                 (Color){ 255, 210, 120, 255 });
    }

    /* ---- 十字準星 ---- */
    DrawLine(sw / 2 - 8, sh / 2, sw / 2 + 8, sh / 2, WHITE);
    DrawLine(sw / 2, sh / 2 - 8, sw / 2, sh / 2 + 8, WHITE);

    /* ---- 破壞時間條（準星下方；僅破壞中顯示） ---- */
    if (data->mineProgress >= 0.0f) {
        float p = data->mineProgress;
        if (p > 1.0f) p = 1.0f;
        const int bw = 64, bh = 6;
        const int bx = sw / 2 - bw / 2;
        const int by = sh / 2 + 16;
        /* 底槽＋進度填充（中性色，不受色彩矩陣偏移影響） */
        DrawRectangle(bx - 1, by - 1, bw + 2, bh + 2,
                      (Color){ 0, 0, 0, 170 });
        DrawRectangle(bx, by, (int)(bw * p), bh,
                      (Color){ 240, 240, 240, 230 });
    }

    /* ---- 副手道具圖示（右下角；空手不顯示） ---- */
    if (data->tool != TOOL_NONE) {
        const int tSize = 40;
        DrawToolIcon(data->tool, sw - tSize - 16, sh - tSize - 14, tSize);
    }
}

/* ============================================================
 * 死亡畫面（feat/health）
 *
 * 字型子集無「死／重／生」等字，標題與按鈕採 ASCII 文字。
 * ============================================================ */

bool Gui_DrawDeathScreen(void)
{
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();

    /* 暗紅覆蓋層 */
    DrawRectangle(0, 0, sw, sh, (Color){ 90, 0, 0, 170 });

    Gui_TextCenter("YOU DIED", sw / 2, sh / 2 - 90, 48,
                   (Color){ 255, 70, 70, 255 });

    /* 重生按鈕 */
    const int bw = 220, bh = 50;
    const int bx = (sw - bw) / 2, by = sh / 2 + 10;
    return Gui_Button((GuiButton){ { bx, by, bw, bh }, "RESPAWN", 20 });
}

/* ============================================================
 * 主選單
 * ============================================================ */

GuiMenuResult Gui_DrawMainMenu(void)
{
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();

    /* 半透明覆蓋層 */
    DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 170 });

    /* 標題與版本 */
    Gui_TextCenter(MC_NAME, sw / 2, sh / 2 - 200, 56, RAYWHITE);
    Gui_TextCenter(TextFormat("v%s", MC_VERSION), sw / 2, sh / 2 - 130, 20,
                   (Color){ 200, 200, 200, 255 });

    /* 按鈕 */
    const int bw = 260, bh = 52, bgap = 16;
    const int bx = (sw - bw) / 2;
    int by = sh / 2 - 60;

    if (Gui_Button((GuiButton){ { bx, by, bw, bh }, "開始遊戲", 20 }))
        return GUI_MENU_CONTINUE;
    by += bh + bgap;
    if (Gui_Button((GuiButton){ { bx, by, bw, bh }, "結束遊戲", 20 }))
        return GUI_MENU_QUIT;

    /* 操作說明 */
    const char *help[] = {
        "WASD 移動    Shift 疾跑    Space 跳躍",
        "滑鼠 視角    左鍵 破壞    右鍵 放置",
        "1-9 / 滾輪 選方塊    Alt 按住 暫停視角    ESC 暫停",
        "B 背包    C craft",
        "F11 全螢幕    視窗可自由縮放",
    };
    for (int i = 0; i < 5; i++)
        Gui_TextCenter(help[i], sw / 2, sh / 2 + 90 + i * 28, 16,
                       (Color){ 220, 220, 220, 255 });

    return GUI_MENU_NONE;
}

/* ============================================================
 * 暫停選單
 * ============================================================ */

GuiMenuResult Gui_DrawPauseMenu(void)
{
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();

    /* 半透明覆蓋層 */
    DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 150 });

    /* 標題 */
    Gui_TextCenter("遊戲暫停", sw / 2, sh / 2 - 190, 44, RAYWHITE);

    /* 按鈕 */
    const int bw = 260, bh = 52, bgap = 16;
    const int bx = (sw - bw) / 2;
    int by = sh / 2 - 80;

    if (Gui_Button((GuiButton){ { bx, by, bw, bh }, "繼續遊戲", 20 }))
        return GUI_MENU_CONTINUE;
    by += bh + bgap;
    if (Gui_Button((GuiButton){ { bx, by, bw, bh }, "存檔並離開", 20 }))
        return GUI_MENU_SAVE_QUIT;
    by += bh + bgap;
    if (Gui_Button((GuiButton){ { bx, by, bw, bh }, "不存檔離開", 20 }))
        return GUI_MENU_QUIT;

    return GUI_MENU_NONE;
}

/* ============================================================
 * 背包畫面（STATE_BACKPACK）
 * ============================================================ */

void Gui_DrawBackpack(const Backpack *bp, Inventory *inv, int *bpHeld)
{
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();
    const bool clicked = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const Vector2 mouse = GetMousePosition();

    /* 半透明覆蓋層 */
    DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 170 });

    /* 標題 */
    Gui_TextCenter("背包", sw / 2, 36, 40, RAYWHITE);

    /* 狀態列：目前拿起的方塊／操作提示 */
    if (*bpHeld >= 0) {
        Gui_TextCenter(TextFormat("已拿起：%s    點擊快捷列格子指派",
                                  ItemLabel((BlockID)*bpHeld)),
                       sw / 2, 92, 18, YELLOW);
    } else {
        Gui_TextCenter("點擊背包中的方塊拿起，再點擊快捷列格子指派",
                       sw / 2, 92, 18, (Color){ 220, 220, 220, 255 });
    }

    /* ---- 方塊種類格（只顯示數量 >0 的種類；基岩不顯示） ---- */
    int typeCount = 0;
    for (int id = 0; id < BLOCK_ID_COUNT; id++)
        if (id != BLOCK_AIR && id != BLOCK_BEDROCK && bp->counts[id] > 0)
            typeCount++;

    if (typeCount == 0) {
        Gui_TextCenter("背包是空的", sw / 2, 200, 20,
                       (Color){ 200, 200, 200, 255 });
    } else {
        const int cell = 64, cgap = 10, maxCols = 7;
        const int cols = typeCount < maxCols ? typeCount : maxCols;
        const int rowH = cell + cgap + 20;   /* 格＋名稱＋行距 */
        const int gridW = cols * cell + (cols - 1) * cgap;
        const int gx = (sw - gridW) / 2;
        const int gy = 140;

        int shown = 0;
        for (int id = 0; id < BLOCK_ID_COUNT; id++) {
            if (id == BLOCK_AIR || id == BLOCK_BEDROCK ||
                bp->counts[id] <= 0) continue;
            const int col = shown % cols;
            const int row = shown / cols;
            shown++;

            Rectangle r = { (float)(gx + col * (cell + cgap)),
                            (float)(gy + row * rowH),
                            (float)cell, (float)cell };
            const bool hover  = CheckCollisionPointRec(mouse, r);
            const bool picked = (*bpHeld == id);

            DrawRectangleRec(r, hover ? (Color){ 180, 180, 180, 220 }
                                      : (Color){ 90, 90, 90, 220 });
            DrawRectangle((int)r.x + 8, (int)r.y + 8, cell - 16, cell - 16,
                          Blocks_Color((BlockID)id));
            DrawRectangleLinesEx(r, 2.0f,
                                 picked ? YELLOW
                                        : (hover ? WHITE
                                                 : (Color){ 200, 200, 200, 255 }));
            /* 名稱（左下）與數量（右上） */
            Gui_Text(ItemLabel((BlockID)id), (int)r.x,
                     (int)(r.y + cell + 2), 14,
                     (Color){ 220, 220, 220, 255 });
            char buf[12];
            snprintf(buf, sizeof(buf), "x%d", bp->counts[id]);
            Gui_Text(buf, (int)(r.x + cell - Gui_TextWidth(buf, 12) - 2),
                     (int)r.y + 2, 12, WHITE);

            /* 點擊：拿起（再點同一格取消） */
            if (hover && clicked)
                *bpHeld = picked ? -1 : id;
        }
    }

    /* ---- 快捷列（拿起方塊時點擊格子完成指派） ---- */
    const int hSize = 52, hgap = 6;
    const int hTotal = INV_SLOT_COUNT * hSize + (INV_SLOT_COUNT - 1) * hgap;
    const int hx = (sw - hTotal) / 2;
    const int hy = sh - 150;
    for (int i = 0; i < INV_SLOT_COUNT; i++) {
        Rectangle r = { (float)(hx + i * (hSize + hgap)), (float)hy,
                        (float)hSize, (float)hSize };
        const bool hover = CheckCollisionPointRec(mouse, r);

        DrawRectangleRec(r, hover ? (Color){ 180, 180, 180, 220 }
                                  : (Color){ 90, 90, 90, 220 });
        DrawRectangleLinesEx(r, 2.0f,
                             hover ? WHITE : (Color){ 200, 200, 200, 255 });
        BlockID sid = inv->slots[i];
        /* 指派種類恆顯示（存量歸零也保留）；基岩不顯示 */
        if (sid != BLOCK_AIR && sid != BLOCK_BEDROCK) {
            DrawRectangle((int)r.x + 8, (int)r.y + 8, hSize - 16, hSize - 16,
                          Blocks_Color(sid));
            /* 背包數量恆顯示於右下角（含 0 與 1） */
            int cnt = Backpack_Count(bp, sid);
            char cbuf[12];
            snprintf(cbuf, sizeof(cbuf), "%d", cnt);
            Gui_Text(cbuf, (int)r.x + hSize - Gui_TextWidth(cbuf, 12) - 2,
                     (int)r.y + hSize - 18, 12, WHITE);
        }
        Gui_Text(TextFormat("%d", i + 1), (int)r.x + 3, (int)r.y + 2, 12,
                 (Color){ 220, 220, 220, 255 });

        /* 點擊：指派持有的方塊並清除拿起 */
        if (hover && clicked && *bpHeld >= 0) {
            inv->slots[i] = (BlockID)*bpHeld;
            *bpHeld = -1;
        }
    }

    /* 底部提示 */
    Gui_TextCenter("B 或 ESC 關閉", sw / 2, sh - 60, 16,
                   (Color){ 200, 200, 200, 255 });
}

/* ============================================================
 * 工作站介面：合成檯／熔爐（feat/craft）
 *
 * 標題用 "Craft"／"Fire"（字型子集碼位），配方列以圖示呈現：
 *   - 每列：輸入圖示（含數量）→ 產物圖示（含數量）
 *   - 各圖示下方附中文名稱標籤（ItemLabel；子集字型已含這些字形）
 *   - 素材足夠的列可點擊合成／燒煉；不足則灰顯
 *   - 回傳被點擊的列索引（-1 無），供 core.c 執行合成／燒煉
 *     （避免在繪製函式中直接修改遊戲狀態）
 * ============================================================ */

/* 以方塊色繪製物品圖示（含數量大字） */
static void DrawItemIcon(BlockID id, int count, int x, int y, int size)
{
    DrawRectangle(x, y, size, size, (Color){ 0, 0, 0, 150 });
    DrawRectangleLines(x, y, size, size, (Color){ 120, 120, 120, 255 });
    if (id == BLOCK_AIR || count <= 0) return;

    DrawRectangle(x + 6, y + 6, size - 12, size - 12, Blocks_Color(id));
    if (count > 1) {
        char buf[12];
        snprintf(buf, sizeof(buf), "%d", count);
        Gui_Text(buf, x + size - 16, y + size - 18, 12, WHITE);
    }
}

/* 圖示下方的中文標籤（可合成／可燒煉時亮色，否則灰顯） */
static void DrawItemLabel(const char *label, int cx, int y, bool active)
{
    if (!label) return;
    Gui_TextCenter(label, cx, y, 15,
                   active ? (Color){ 230, 230, 230, 255 }
                          : (Color){ 130, 130, 130, 255 });
}

/* 工作站背景覆蓋層：半透明黑＋標題＋關閉提示 */
static void DrawStationOverlay(const char *title, const char *hint)
{
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();
    DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 170 });
    Gui_TextCenter(title, sw / 2, 40, 40, RAYWHITE);
    Gui_TextCenter(hint, sw / 2, sh - 40, 16,
                   (Color){ 200, 200, 200, 255 });
}

int Gui_DrawCrafting(const Backpack *bp)
{
    const int sw = GetScreenWidth();

    DrawStationOverlay("Craft", "C 或 ESC 離開");

    /* 配方列版面：2 欄 x 5 列，每列含輸入圖示與產物圖示（下方附中文標籤） */
    const int iconSize = 40;
    const int rowH     = 68;
    const int colGap   = 24;
    const int panelW   = 640;
    const int panelX   = (sw - panelW) / 2;
    const int panelY   = 100;
    const int colW     = (panelW - colGap) / 2;

    int clickedRow = -1;
    int n = Craft_RecipeCount();
    for (int i = 0; i < n; i++) {
        CraftInput inputs[CRAFT_MAX_INPUTS];
        BlockID outId;
        int outCount;
        int nInputs = Craft_GetRecipe(i, inputs, CRAFT_MAX_INPUTS,
                                      &outId, &outCount);
        if (nInputs <= 0) continue;

        int col = i % 2;
        int row = i / 2;
        int rx = panelX + col * (colW + colGap);
        int ry = panelY + row * rowH;

        /* 素材足夠？（決定列的可點擊性與灰顯） */
        bool canCraft = true;
        for (int k = 0; k < nInputs; k++)
            if (Backpack_Count(bp, inputs[k].id) < inputs[k].count)
                canCraft = false;

        Rectangle rowRect = { (float)rx, (float)ry, (float)colW,
                              (float)(rowH - 8) };
        bool hover = canCraft &&
                     CheckCollisionPointRec(GetMousePosition(), rowRect);
        if (hover)
            DrawRectangleRec(rowRect, (Color){ 255, 255, 255, 30 });

        /* 輸入圖示列（下方附中文標籤） */
        int ix = rx;
        for (int k = 0; k < nInputs; k++) {
            DrawItemIcon(inputs[k].id, inputs[k].count, ix, ry + 2, iconSize);
            DrawItemLabel(ItemLabel(inputs[k].id),
                          ix + iconSize / 2, ry + iconSize + 6, canCraft);
            ix += iconSize + 6;
        }

        /* 箭頭 */
        int arrowX = rx + nInputs * (iconSize + 6) + 4;
        DrawLine(arrowX, ry + iconSize / 2 + 2,
                 arrowX + 18, ry + iconSize / 2 + 2,
                 canCraft ? WHITE : (Color){ 120, 120, 120, 255 });
        DrawLine(arrowX + 18, ry + iconSize / 2 + 2,
                 arrowX + 12, ry + iconSize / 2 - 4,
                 canCraft ? WHITE : (Color){ 120, 120, 120, 255 });
        DrawLine(arrowX + 18, ry + iconSize / 2 + 2,
                 arrowX + 12, ry + iconSize / 2 + 8,
                 canCraft ? WHITE : (Color){ 120, 120, 120, 255 });

        /* 產物圖示（下方附中文標籤） */
        int ox = rx + colW - iconSize - 4;
        DrawItemIcon(outId, outCount, ox, ry + 2, iconSize);
        DrawItemLabel(ItemLabel(outId), ox + iconSize / 2,
                      ry + iconSize + 6, canCraft);

        /* 點擊合成（素材足夠時） */
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            clickedRow = i;
    }

    return clickedRow;
}

int Gui_DrawFurnace(const Backpack *bp)
{
    const int sw = GetScreenWidth();

    DrawStationOverlay("Fire", "ESC 離開");

    /* 燒煉列版面：4 列，每列輸入圖示→產物圖示（下方附中文標籤） */
    const int iconSize = 40;
    const int rowH     = 72;
    const int panelW   = 420;
    const int panelX   = (sw - panelW) / 2;
    const int panelY   = 140;

    int clickedRow = -1;
    int n = Smelt_RecipeCount();
    for (int i = 0; i < n; i++) {
        BlockID inId, outId;
        int inCount, outCount;
        if (!Smelt_GetRecipe(i, &inId, &inCount, &outId, &outCount))
            continue;

        int ry = panelY + i * rowH;

        /* 素材足夠＋燃料足夠？ */
        bool canSmelt = Backpack_Count(bp, inId) >= inCount &&
                        Backpack_Count(bp, BLOCK_COAL) >= 1;

        Rectangle rowRect = { (float)panelX, (float)ry, (float)panelW,
                              (float)(rowH - 10) };
        bool hover = canSmelt &&
                     CheckCollisionPointRec(GetMousePosition(), rowRect);
        if (hover)
            DrawRectangleRec(rowRect, (Color){ 255, 255, 255, 30 });

        /* 輸入圖示（下方附中文標籤） */
        DrawItemIcon(inId, inCount, panelX + 8, ry + 2, iconSize);
        DrawItemLabel(ItemLabel(inId), panelX + 8 + iconSize / 2,
                      ry + iconSize + 6, canSmelt);

        /* 火焰箭頭（燒煉提示） */
        int arrowX = panelX + 8 + iconSize + 10;
        Color arrowC = canSmelt ? (Color){ 255, 160, 60, 255 }
                                : (Color){ 120, 120, 120, 255 };
        DrawLine(arrowX, ry + iconSize / 2 + 2,
                 arrowX + 24, ry + iconSize / 2 + 2, arrowC);
        DrawLine(arrowX + 24, ry + iconSize / 2 + 2,
                 arrowX + 17, ry + iconSize / 2 - 5, arrowC);
        DrawLine(arrowX + 24, ry + iconSize / 2 + 2,
                 arrowX + 17, ry + iconSize / 2 + 9, arrowC);

        /* 燃料提示（煤炭圖示，下方附中文標籤） */
        int fuelX = panelX + panelW - iconSize * 2 - 16;
        DrawItemIcon(BLOCK_COAL, Backpack_Count(bp, BLOCK_COAL),
                     fuelX, ry + 2, iconSize);
        DrawItemLabel(ItemLabel(BLOCK_COAL), fuelX + iconSize / 2,
                      ry + iconSize + 6, canSmelt);

        /* 產物圖示（下方附中文標籤） */
        int outX = panelX + panelW - iconSize - 8;
        DrawItemIcon(outId, outCount, outX, ry + 2, iconSize);
        DrawItemLabel(ItemLabel(outId), outX + iconSize / 2,
                      ry + iconSize + 6, canSmelt);

        /* 點擊燒煉（素材＋燃料足夠時） */
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            clickedRow = i;
    }

    return clickedRow;
}