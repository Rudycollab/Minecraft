# Minecraft C

用 **C 語言**（搭配 [raylib](https://www.raylib.com/)）製作的 Minecraft 風格遊戲。

## 環境需求

- MinGW-w64（gcc）
- raylib 6.2（已內含於 `external/raylib/`）

## 建置與執行

```sh
mingw32-make        # 編譯，產生 minecraft.exe
mingw32-make run    # 執行
mingw32-make clean  # 清除編譯產物
```

## 操作

| 按鍵 | 功能 |
|------|------|
| `W A S D` | 移動 |
| 滑鼠 | 視角 |
| `Shift` | 疾跑 |
| `Space` | 跳躍 |
| `Alt`（按住） | 暫停視角（游標自由移動） |
| 左鍵 | 破壞選取方塊 |
| 右鍵 | 放置方塊 |
| `1`–`9` / 滾輪 | 切換快捷列方塊 |
| `ESC` | 暫停選單（繼續／存檔並離開／不存檔離開） |
| 關閉視窗 | 離開（自動存檔） |

啟動後先進**主選單**（開始遊戲／結束遊戲＋操作說明），
點「開始遊戲」進入世界；遊戲中 `ESC` 叫出暫停選單。

## 介面

- HUD：快捷列（方塊色塊＋編號＋選取框）、狀態列（版本／FPS／座標）、十字準星
- 主選單與暫停選單：滑鼠點擊按鈕操作
- UI 字型：Noto Sans TC 子集（`external/fonts/ui.ttf`，SIL OFL 1.1，
  僅含介面用到的字，約 100 KB；來源與重新產生方式見該目錄 README）

## 存檔

- 存檔檔：`world.sav`（二進位，已加入 `.gitignore`）
- 啟動時若存在存檔自動載入；不存在或損毀時以全新世界開始
- 關閉視窗或選單離開時自動存檔；暫停選單可選「不存檔離開」
- 只儲存「與地形生成結果不同的方塊」（玩家破壞／放置的差異）、
  玩家位置與視角、物品欄；地形本身由確定性世界生成重建

## 分支結構

| 分支 | 功用 |
|------|------|
| `main` | 主線，僅放穩定可執行版本 |
| `feat/core` | 核心引擎：遊戲迴圈、狀態機 |
| `feat/rendering` | 渲染系統：chunk 繪製、光照 |
| `feat/world-gen` | 世界生成：地形、Noise |
| `feat/blocks` | 方塊系統：放置、破壞、物品欄 |
| `feat/player` | 玩家控制：移動、碰撞、第一人稱 |
| `feat/physics` | 物理：重力、碰撞偵測 |
| `feat/crafting` | 合成系統 |
| `feat/mobs` | 生物：生成、AI |
| `feat/save-load` | 存檔系統 |
| `feat/gui` | 介面：HUD、選單 |
| `feat/audio` | 聲音系統 |
| `feat/network` | 多人連線 |
| `docs` | 文件 |

## 專案結構

```
Minecraft.h        共用工標頭（常數、型別、列舉）
core.h / core.c    核心引擎：視窗、主迴圈、遊戲狀態機
blocks.h / blocks.c 方塊系統：定義、Chunk 儲存、射線投射、物品欄
worldgen.h / worldgen.c 世界生成：value noise 地形、水層、樹木
rendering.h / rendering.c chunk mesh 渲染：面剔除、定向明暗、髒標記重建
physics.h / physics.c 玩家物理：重力、跳躍、AABB 逐軸碰撞、行走
player.h / player.c   玩家控制：視角、行走疾跑跳躍、頭部搖晃
save.h / save.c     存檔／讀檔：方塊差異偵測、二進位存檔、自動存載
gui.h / gui.c       圖形介面：UI 字型、HUD、主選單、暫停選單
main.c             進入點（只呼叫 Core_Run）
Makefile           建置腳本（多檔編譯，自動檢測 Windows/Linux）
external/raylib/   raylib 6.2
external/fonts/    UI 字型（Noto Sans TC 子集＋OFL 授權）
```
