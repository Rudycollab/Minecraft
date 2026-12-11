/*
 * main.c - 遊戲進入點
 *
 * 引擎邏輯全部集中在 core.c（feat/core），
 * 本檔案只負責呼叫核心執行函式。
 */
#include "core.h"

int main(void)
{
    Core_Run();
    return 0;
}