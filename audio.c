/*
 * audio.c - 音效（feat/audio）
 *
 * 實作要點：
 *   - 無外部音效素材檔：初始化時於記憶體中合成 16-bit 單聲道 PCM
 *     （噪音脈衝＋正弦掃描），自行組出 RIFF/WAVE 標頭位元組後，
 *     經 LoadWaveFromMemory(".wav", ...) + LoadSoundFromWave 載入。
 *     樣本率 22050 Hz、最長 1 秒，單一音效僅數 KB～數百 KB。
 *   - 每次播放前以 SetSoundPitch 套用輕微隨機音高變化，避免單調。
 *   - 音訊裝置不可用時（IsAudioDeviceReady() == false，
 *     如無音效的環境）所有播放介面為 no-op，遊戲照常執行。
 *   - 位元組序：WAV 為小端序，目標平台（win64／Linux x64）皆小端，
 *     直接以 uint16/uint32 寫入（與 save.c 相同前提）。
 */
#include "audio.h"
#include "raylib.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================
 * 內部常數
 * ============================================================ */

#define AUDIO_SAMPLE_RATE   22050  /* 合成樣本率（Hz） */
#define AUDIO_MAX_SAMPLES   AUDIO_SAMPLE_RATE  /* 最長 1 秒（動物叫聲較長） */

/* 音效索引 */
enum SoundIndex {
    SND_BREAK,     /* 方塊破壞 */
    SND_PLACE,     /* 方塊放置 */
    SND_FOOTSTEP,  /* 腳步 */
    SND_JUMP,      /* 跳躍 */
    SND_LAND,      /* 落地 */
    SND_UI,        /* UI 點擊 */
    SND_EAT,       /* 吃肉 */
    SND_COW,       /* 牛叫聲 */
    SND_SHEEP,     /* 羊叫聲 */
    SND_PIG,       /* 豬叫聲 */
    SND_CHICKEN,   /* 雞叫聲 */
    SND_HURT,      /* 受傷（溺水／岩漿疼痛悶哼） */
    SND_COUNT
};

/* ============================================================
 * 模組狀態
 * ============================================================ */

static Sound sounds[SND_COUNT];        /* 已載入的音效 */
static bool  soundsLoaded[SND_COUNT];  /* 各音效是否成功載入 */
static bool  audioReady = false;       /* 音訊裝置是否可用 */

/* ============================================================
 * WAV 組裝與合成
 * ============================================================ */

/* 將 float 樣本組為 16-bit 單聲道 WAV 檔案位元組（malloc，呼叫端 free） */
static uint8_t *BuildWav(const float *samples, int count, int *outSize)
{
    int dataSize = count * 2;          /* 16-bit 單聲道 */
    int total    = 44 + dataSize;      /* 44 位元組標準 WAV 標頭 */
    uint8_t *buf = (uint8_t *)malloc((size_t)total);
    if (!buf) return NULL;

    /* RIFF 標頭 */
    uint32_t riffSize = (uint32_t)(total - 8);
    uint32_t fmtSize  = 16;
    uint16_t audioFormat = 1;          /* PCM */
    uint16_t channels    = 1;
    uint32_t sampleRate  = AUDIO_SAMPLE_RATE;
    uint32_t byteRate    = sampleRate * channels * 2;
    uint16_t blockAlign  = (uint16_t)(channels * 2);
    uint16_t bitsPerSample = 16;
    uint32_t dataSizeU = (uint32_t)dataSize;

    memcpy(buf +  0, "RIFF", 4);
    memcpy(buf +  4, &riffSize,     4);
    memcpy(buf +  8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    memcpy(buf + 16, &fmtSize,      4);
    memcpy(buf + 20, &audioFormat,  2);
    memcpy(buf + 22, &channels,     2);
    memcpy(buf + 24, &sampleRate,   4);
    memcpy(buf + 28, &byteRate,     4);
    memcpy(buf + 32, &blockAlign,   2);
    memcpy(buf + 34, &bitsPerSample, 2);
    memcpy(buf + 36, "data", 4);
    memcpy(buf + 40, &dataSizeU,    4);

    for (int i = 0; i < count; i++) {
        float v = samples[i];
        if (v >  1.0f) v =  1.0f;
        if (v < -1.0f) v = -1.0f;
        int16_t s = (int16_t)(v * 32767.0f);
        memcpy(buf + 44 + i * 2, &s, 2);
    }

    *outSize = total;
    return buf;
}

/* 合成的噪音脈衝：白噪音經一極低通軟化，指數衰減包絡。
 * cutoff 為一極係數（0~1，越大越亮）；decay 越大衰減越快 */
static void SynthThud(float *out, int count, float cutoff,
                      float decay, float amp)
{
    float lp = 0.0f;
    for (int i = 0; i < count; i++) {
        float t     = (float)i / (float)count;
        float env   = expf(-t * decay);
        float noise = GetRandomValue(-1000, 1000) / 1000.0f;
        lp += cutoff * (noise - lp);
        out[i] = lp * env * amp;
    }
}

/* 合成的正弦掃描：f0 -> f1 線性掃頻，短attack＋指數衰減包絡 */
static void SynthSweep(float *out, int count, float f0, float f1,
                       float amp, float decay)
{
    float phase = 0.0f;
    for (int i = 0; i < count; i++) {
        float t = (float)i / (float)count;
        float f = f0 + (f1 - f0) * t;
        phase += 2.0f * PI * f / (float)AUDIO_SAMPLE_RATE;
        float env = (t < 0.04f) ? t / 0.04f
                                : expf(-(t - 0.04f) * decay);
        out[i] = sinf(phase) * env * amp;
    }
}

/* 合成的叫聲：掃頻正弦＋抖動（vibrato）與顫音（tremolo），
 * 模擬動物叫聲的共鳴起伏；tremoloHz 為振幅抖動頻率（Hz） */
static void SynthVoice(float *out, int count, float f0, float f1,
                       float tremoloHz, float tremoloDepth,
                       float amp, float decay)
{
    float phase = 0.0f;
    for (int i = 0; i < count; i++) {
        float t = (float)i / (float)count;
        float f = f0 + (f1 - f0) * t;
        phase += 2.0f * PI * f / (float)AUDIO_SAMPLE_RATE;
        float trem = 1.0f - tremoloDepth * 0.5f *
                     (1.0f + sinf(2.0f * PI * tremoloHz *
                                  (float)i / (float)AUDIO_SAMPLE_RATE));
        float env = (t < 0.06f) ? t / 0.06f
                                : expf(-(t - 0.06f) * decay);
        out[i] = sinf(phase) * trem * env * amp;
    }
}

/* 合成樣本 -> WAV 位元組 -> Sound；失敗回傳 false */
static bool LoadSynth(Sound *out, const float *samples, int count)
{
    int    wavSize = 0;
    uint8_t *wav   = BuildWav(samples, count, &wavSize);
    if (!wav) return false;

    Wave wave = LoadWaveFromMemory(".wav", wav, wavSize);
    free(wav);
    if (!wave.data || wave.frameCount == 0) return false;

    *out = LoadSoundFromWave(wave);
    UnloadWave(wave);
    return IsSoundValid(*out);
}

/* 合成並載入全部音效；回傳成功載入數 */
static int LoadAllSounds(void)
{
    float buf[AUDIO_MAX_SAMPLES];
    int loaded = 0;

    /* 破壞：較長的噪音悶響（土石感） */
    int n = AUDIO_SAMPLE_RATE * 18 / 100;
    SynthThud(buf, n, 0.10f, 22.0f, 0.85f);
    soundsLoaded[SND_BREAK] = LoadSynth(&sounds[SND_BREAK], buf, n);
    if (soundsLoaded[SND_BREAK]) loaded++;

    /* 放置：較短、較亮的輕敲 */
    n = AUDIO_SAMPLE_RATE * 12 / 100;
    SynthThud(buf, n, 0.22f, 30.0f, 0.70f);
    soundsLoaded[SND_PLACE] = LoadSynth(&sounds[SND_PLACE], buf, n);
    if (soundsLoaded[SND_PLACE]) loaded++;

    /* 腳步：短而低的噪音脈衝 */
    n = AUDIO_SAMPLE_RATE * 9 / 100;
    SynthThud(buf, n, 0.14f, 38.0f, 0.60f);
    soundsLoaded[SND_FOOTSTEP] = LoadSynth(&sounds[SND_FOOTSTEP], buf, n);
    if (soundsLoaded[SND_FOOTSTEP]) loaded++;

    /* 跳躍：低音向上掃描（輕盈感） */
    n = AUDIO_SAMPLE_RATE * 12 / 100;
    SynthSweep(buf, n, 180.0f, 420.0f, 0.50f, 18.0f);
    soundsLoaded[SND_JUMP] = LoadSynth(&sounds[SND_JUMP], buf, n);
    if (soundsLoaded[SND_JUMP]) loaded++;

    /* 落地：低音向下悶響＋少量噪音 */
    n = AUDIO_SAMPLE_RATE * 16 / 100;
    SynthSweep(buf, n, 130.0f, 55.0f, 0.80f, 20.0f);
    for (int i = 0; i < n / 4; i++)  /* 前 1/4 混入噪音增加撞擊感 */
        buf[i] += (GetRandomValue(-1000, 1000) / 1000.0f) * 0.15f;
    soundsLoaded[SND_LAND] = LoadSynth(&sounds[SND_LAND], buf, n);
    if (soundsLoaded[SND_LAND]) loaded++;

    /* UI 點擊：短促下雙音 blip */
    n = AUDIO_SAMPLE_RATE * 8 / 100;
    SynthSweep(buf, n, 880.0f, 660.0f, 0.45f, 30.0f);
    soundsLoaded[SND_UI] = LoadSynth(&sounds[SND_UI], buf, n);
    if (soundsLoaded[SND_UI]) loaded++;

    /* 吃肉：兩段短「咀嚼」悶響（低通噪音脈衝，中間留些許空隙） */
    n = AUDIO_SAMPLE_RATE * 16 / 100;
    int bite = n / 4;
    SynthThud(buf, bite, 0.15f, 30.0f, 0.50f);
    SynthThud(buf + bite * 2, bite, 0.15f, 30.0f, 0.45f);
    soundsLoaded[SND_EAT] = LoadSynth(&sounds[SND_EAT], buf, n);
    if (soundsLoaded[SND_EAT]) loaded++;

    /* 牛：低頻「哞」——慢掃頻＋輕微顫音，較長 */
    n = AUDIO_SAMPLE_RATE * 60 / 100;
    SynthVoice(buf, n, 220.0f, 160.0f, 6.0f, 0.35f, 0.75f, 3.5f);
    soundsLoaded[SND_COW] = LoadSynth(&sounds[SND_COW], buf, n);
    if (soundsLoaded[SND_COW]) loaded++;

    /* 羊：中頻「咩」——較快顫音，帶一點鼻音感 */
    n = AUDIO_SAMPLE_RATE * 45 / 100;
    SynthVoice(buf, n, 370.0f, 320.0f, 9.0f, 0.55f, 0.60f, 5.0f);
    soundsLoaded[SND_SHEEP] = LoadSynth(&sounds[SND_SHEEP], buf, n);
    if (soundsLoaded[SND_SHEEP]) loaded++;

    /* 豬：「呼嚕」——低掃頻＋前半混噪音（鼻息感） */
    n = AUDIO_SAMPLE_RATE * 35 / 100;
    SynthSweep(buf, n, 260.0f, 140.0f, 0.65f, 12.0f);
    for (int i = 0; i < n / 2; i++)
        buf[i] += (GetRandomValue(-1000, 1000) / 1000.0f) * 0.20f;
    soundsLoaded[SND_PIG] = LoadSynth(&sounds[SND_PIG], buf, n);
    if (soundsLoaded[SND_PIG]) loaded++;

    /* 雞：「嘰嘰」——高頻短 chirp，先上後下的雙段掃頻 */
    n = AUDIO_SAMPLE_RATE * 18 / 100;
    int half = n / 2;
    SynthSweep(buf, half, 1300.0f, 2400.0f, 0.45f, 10.0f);
    SynthSweep(buf + half, n - half, 2400.0f, 1100.0f, 0.40f, 14.0f);
    soundsLoaded[SND_CHICKEN] = LoadSynth(&sounds[SND_CHICKEN], buf, n);
    if (soundsLoaded[SND_CHICKEN]) loaded++;

    /* 受傷：短促下掃「唔」＋噪音（疼痛悶哼；溺水／岩漿用） */
    n = AUDIO_SAMPLE_RATE * 14 / 100;
    SynthSweep(buf, n, 330.0f, 130.0f, 0.55f, 16.0f);
    for (int i = 0; i < n / 3; i++)  /* 前 1/3 混入噪音增加粗糙痛感 */
        buf[i] += (GetRandomValue(-1000, 1000) / 1000.0f) * 0.18f;
    soundsLoaded[SND_HURT] = LoadSynth(&sounds[SND_HURT], buf, n);
    if (soundsLoaded[SND_HURT]) loaded++;

    return loaded;
}

/* ============================================================
 * 播放工具
 * ============================================================ */

/* 播放指定音效：basePitch 為基準音高，jitter 為隨機變化幅度（0~1） */
static void Play(int idx, float volume, float basePitch, float jitter)
{
    if (!audioReady || !soundsLoaded[idx]) return;

    SetSoundVolume(sounds[idx], volume);
    float j = (GetRandomValue(-100, 100) / 100.0f) * jitter;
    SetSoundPitch(sounds[idx], basePitch * (1.0f + j));
    PlaySound(sounds[idx]);
}

/* 依方塊類型決定破壞／放置的音高與音量乘數 */
static void BlockTone(BlockID id, float *pitch, float *volume)
{
    switch (id) {
        case BLOCK_STONE:
        case BLOCK_BEDROCK:               /* 石質：低沉 */
            *pitch = 0.80f; *volume = 1.00f; break;
        case BLOCK_WOOD:                  /* 木質：稍亮 */
            *pitch = 1.15f; *volume = 0.85f; break;
        case BLOCK_LEAVES:                /* 葉片：細碎 */
            *pitch = 1.40f; *volume = 0.50f; break;
        case BLOCK_GRASS:
        case BLOCK_DIRT:
        case BLOCK_SAND:                  /* 土壤：柔軟 */
            *pitch = 0.95f; *volume = 0.70f; break;
        default:                          /* 其他：中性 */
            *pitch = 1.00f; *volume = 0.80f; break;
    }
}

/* ============================================================
 * 公開介面
 * ============================================================ */

void Audio_Init(void)
{
    InitAudioDevice();
    audioReady = IsAudioDeviceReady();
    if (!audioReady) {
        TraceLog(LOG_WARNING, "音訊裝置不可用，音效已停用");
        return;
    }

    SetMasterVolume(1.0f);
    int loaded = LoadAllSounds();
    TraceLog(LOG_INFO, "音效初始化完成：%d/%d 個音效已載入",
             loaded, SND_COUNT);
}

void Audio_Shutdown(void)
{
    if (!audioReady) return;

    for (int i = 0; i < SND_COUNT; i++) {
        if (soundsLoaded[i]) {
            UnloadSound(sounds[i]);
            soundsLoaded[i] = false;
        }
    }
    CloseAudioDevice();
    audioReady = false;
}

void Audio_SetMasterVolume(float volume)
{
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (audioReady) SetMasterVolume(volume);
}

void Audio_PlayBreak(BlockID id)
{
    float pitch, volume;
    BlockTone(id, &pitch, &volume);
    Play(SND_BREAK, volume, pitch, 0.08f);
}

void Audio_PlayPlace(BlockID id)
{
    float pitch, volume;
    BlockTone(id, &pitch, &volume);
    Play(SND_PLACE, volume, pitch, 0.08f);
}

void Audio_PlayFootstep(void)
{
    Play(SND_FOOTSTEP, 0.45f, 1.0f, 0.12f);
}

void Audio_PlayJump(void)
{
    Play(SND_JUMP, 0.55f, 1.0f, 0.05f);
}

void Audio_PlayLand(float impactSpeed)
{
    /* 撞擊越重音量大：8 格／秒達最大 */
    float volume = impactSpeed / 8.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (volume < 0.25f) volume = 0.25f;
    Play(SND_LAND, volume, 1.0f, 0.05f);
}

void Audio_PlayUiClick(void)
{
    Play(SND_UI, 0.50f, 1.0f, 0.0f);
}

void Audio_PlayEat(void)
{
    Play(SND_EAT, 0.55f, 1.0f, 0.10f);
}

void Audio_PlayHurt(void)
{
    Play(SND_HURT, 0.60f, 1.0f, 0.12f);
}

void Audio_PlayAnimal(AnimalSound type)
{
    static const int idx[ANIMAL_COUNT] = {
        SND_COW, SND_SHEEP, SND_PIG, SND_CHICKEN,
    };
    if (type < 0 || type >= ANIMAL_COUNT) return;
    /* 各動物基準音高／音量微調＋隨機音高變化 */
    static const float vol[ANIMAL_COUNT] = { 0.55f, 0.50f, 0.50f, 0.40f };
    Play(idx[type], vol[type], 1.0f, 0.10f);
}