# UI 字型

`ui.ttf`：Noto Sans CJK TC（SIL OFL 1.1，授權全文見 `OFL.txt`）
子集化後的 UI 字型，僅含程式介面用到的字（ASCII＋簡體繁體 UI 字），
約 100 KB（原始可變字型 36 MB）。

## 重新產生

1. 下載 `NotoSansCJKtc-VF.ttf`
   （https://github.com/notofonts/noto-cjk → Sans/Variable/TTF/）
2. 以 fontTools 實例化 wght=400 後，用 `subset.Subsetter`
   只保留 UI 用到的字（含 ASCII U+0020–007E）。
3. 新增 UI 文字時記得多帶幾個字，否則會缺字（顯示為空白／豆腐）。