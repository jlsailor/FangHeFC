#include "engine.h"
#define RETRO_API
#include "libretro.h"
#include <mmsystem.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <cmath>

bool runningGame = false, paused = false;
fs::path currentRom;
double frameRate = 60.0988;
unsigned frameW = 0, frameH = 0;
std::vector<uint32_t> pixels;
static std::vector<unsigned char> cartridge, lastBattery;
static std::string path8, dir8, name8, systemDir8;
static wstring gameId;
static retro_game_info_ext ext{};
static std::array<bool, 256> held{};
static std::array<uint16_t, 2> buttons{};
// Independent phases let either player start A or B with an immediate press.
static std::array<std::array<double, 2>, 2> turboPhase{};
static std::map<std::string, std::string> options;
static HWAVEOUT wave{};
static constexpr size_t MaxInputFrames = 2048;
static constexpr size_t MaxOutputFrames = (MaxInputFrames * 100 + MinSpeed - 1) / MinSpeed;
static unsigned audioPhase = 0;
static std::array<int16_t, 2> previousSample{};
struct AudioBlock {
    WAVEHDR hdr{};
    std::array<int16_t, MaxOutputFrames * 2> samples{};
};
static std::array<AudioBlock, 8> blocks{};
static unsigned nextBlock = 0;
static constexpr int controlIds[] = {RETRO_DEVICE_ID_JOYPAD_UP,     RETRO_DEVICE_ID_JOYPAD_DOWN,
                                     RETRO_DEVICE_ID_JOYPAD_LEFT,   RETRO_DEVICE_ID_JOYPAD_RIGHT,
                                     RETRO_DEVICE_ID_JOYPAD_A,      RETRO_DEVICE_ID_JOYPAD_B,
                                     RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START};
static bool environment(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *static_cast<retro_pixel_format *>(data) == RETRO_PIXEL_FORMAT_XRGB8888;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *static_cast<bool *>(data) = true;
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
        return true;
    case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT:
        *static_cast<const retro_game_info_ext **>(data) = &ext;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char **>(data) = systemDir8.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool *>(data) = false;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
        if (data)
            for (auto v = static_cast<retro_variable *>(data); v->key; ++v) {
                std::string val = v->value ? v->value : "";
                auto pos = val.find("; ");
                if (pos != std::string::npos) {
                    val.erase(0, pos + 2);
                    options[v->key] = val.substr(0, val.find('|'));
                }
            }
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto *v = static_cast<retro_variable *>(data);
        auto it = options.find(v->key);
        v->value = (it != options.end()) ? it->second.c_str() : nullptr;
        return v->value != nullptr;
    }
    default:
        return false;
    }
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data || !w || !h || w > 1024 || h > 1024 || pitch < w * 4)
        return;
    frameW = w;
    frameH = h;
    pixels.resize(size_t(w) * h);
    for (unsigned y = 0; y < h; ++y)
        memcpy(pixels.data() + size_t(y) * w, static_cast<const uint8_t *>(data) + y * pitch, w * 4);
}
void silence() {
    audioPhase = 0;
    previousSample = {};
    if (wave)
        waveOutReset(wave);
}
static void closeAudio() {
    if (!wave)
        return;
    silence();
    for (auto &b : blocks)
        if (b.hdr.dwFlags & WHDR_PREPARED)
            waveOutUnprepareHeader(wave, &b.hdr, sizeof(b.hdr));
    waveOutClose(wave);
    wave = nullptr;
    nextBlock = 0;
}
static void openAudio(DWORD rate) {
    closeAudio();
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.wBitsPerSample = 16;
    f.nSamplesPerSec = rate;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = rate * 4;
    if (waveOutOpen(&wave, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
        wave = nullptr;
}
static size_t audio(const int16_t *src, size_t frames) {
    if (!wave || muted || !volume || !frames || frames > MaxInputFrames)
        return frames;
    auto &b = blocks[nextBlock];
    if (b.hdr.dwFlags & WHDR_INQUEUE)
        return frames;
    if (b.hdr.dwFlags & WHDR_PREPARED)
        waveOutUnprepareHeader(wave, &b.hdr, sizeof(b.hdr));
    size_t outputFrames = frames;
    if (speedPercent == 100) {
        for (size_t i = 0; i < frames * 2; ++i)
            b.samples[i] = int16_t(int(src[i]) * volume / 100);
    } else {
        // Keep a fixed device sample rate. Carry the fractional source position and the
        // last stereo sample across callbacks so arbitrary speeds do not drift at frame boundaries.
        outputFrames = 0;
        const unsigned end = unsigned(frames * 100);
        for (; audioPhase < end; audioPhase += speedPercent) {
            const size_t index = audioPhase / 100;
            const int fraction = audioPhase % 100;
            for (int c = 0; c < 2; ++c) {
                int a = index ? src[(index - 1) * 2 + c] : previousSample[c];
                int bval = src[index * 2 + c];
                int sample = (a * (100 - fraction) + bval * fraction) / 100;
                b.samples[outputFrames * 2 + c] = int16_t(sample * volume / 100);
            }
            ++outputFrames;
        }
        audioPhase -= end;
    }
    previousSample = {src[frames * 2 - 2], src[frames * 2 - 1]};
    if (!outputFrames)
        return frames;
    b.hdr = {};
    b.hdr.lpData = reinterpret_cast<char *>(b.samples.data());
    b.hdr.dwBufferLength = DWORD(outputFrames * 4);
    if (waveOutPrepareHeader(wave, &b.hdr, sizeof(b.hdr)) == MMSYSERR_NOERROR &&
        waveOutWrite(wave, &b.hdr, sizeof(b.hdr)) == MMSYSERR_NOERROR)
        nextBlock = (nextBlock + 1) % blocks.size();
    return frames;
}
void clearKeys() {
    turboPhase = {};
    held.fill(false);
    buttons.fill(0);
}
void keyboard(UINT vk, bool down) {
    if (vk < held.size())
        held[vk] = down;
}
static void poll() {
    buttons.fill(0);
    if (GetForegroundWindow() != mainWin) {
        turboPhase = {};
        return;
    }
    for (unsigned p = 0; p < 2; ++p) {
        const auto pad = padState(p);
        auto pressed = [&](int i) {
            int k = bindings.keys[p][i], b = bindings.pads[p][i];
            return (k && held[k]) || (b && (pad & (1ul << b)));
        };
        for (size_t i = 0; i < std::size(controlIds); ++i)
            if (pressed(int(i)))
                buttons[p] |= 1u << controlIds[i];
        for (int t = 0; t < 2; ++t) {
            auto &phase = turboPhase[p][t];
            if (!pressed(TurboA + t)) {
                phase = 0;
                continue;
            }
            if (phase < 0.5)
                buttons[p] |= 1u << controlIds[ButtonA + t];
            phase += turboHz[p][t] / frameRate;
            if (phase >= 1)
                phase -= 1;
        }
    }
}
static int16_t input(unsigned p, unsigned dev, unsigned idx, unsigned id) {
    if (p >= 2 || dev != RETRO_DEVICE_JOYPAD || idx)
        return 0;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
        return int16_t(buttons[p]);
    return id < 16 && (buttons[p] & (1u << id)) ? 1 : 0;
}
void initEngine() {
    systemDir8 = dataDir.u8string();
    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_audio_sample([](int16_t, int16_t) {});
    retro_set_audio_sample_batch(audio);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_init();
}
static wstring identify(const std::vector<unsigned char> &rom) {
    BCRYPT_ALG_HANDLE a{};
    BCRYPT_HASH_HANDLE h{};
    unsigned char digest[32]{};
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return {};
    bool ok = BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) >= 0 &&
              BCryptHashData(h, const_cast<PUCHAR>(rom.data()), ULONG(rom.size()), 0) >= 0 &&
              BCryptFinishHash(h, digest, sizeof(digest), 0) >= 0;
    if (h)
        BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(a, 0);
    if (!ok)
        return {};
    const wchar_t *hex = L"0123456789abcdef";
    wstring hash;
    for (auto b : digest) {
        hash += hex[b >> 4];
        hash += hex[b & 15];
    }
    return hash;
}
static fs::path savePath(const wstring &suffix) {
    return dataDir / L"saves" / (gameId + suffix);
}
bool batterySave() {
    if (!runningGame)
        return true;
    auto *p = static_cast<unsigned char *>(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
    auto n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (!p || !n || (lastBattery.size() == n && !memcmp(p, lastBattery.data(), n)))
        return true;
    if (!atomicWrite(savePath(L".sav"), p, n))
        return false;
    lastBattery.assign(p, p + n);
    return true;
}
static void unload() {
    clearKeys();
    closeAudio();
    if (runningGame)
        retro_unload_game();
    runningGame = false;
    currentRom.clear();
    frameW = frameH = 0;
    pixels.clear();
    lastBattery.clear();
}
static bool mount(const fs::path &path, const wstring &id) {
    path8 = path.u8string();
    dir8 = path.parent_path().u8string();
    name8 = path.stem().u8string();
    ext = {};
    ext.full_path = path8.c_str();
    ext.dir = dir8.c_str();
    ext.name = name8.c_str();
    ext.ext = "nes";
    ext.data = cartridge.data();
    ext.size = cartridge.size();
    ext.persistent_data = true;
    retro_game_info info{path8.c_str(), cartridge.data(), cartridge.size(), nullptr};
    if (!retro_load_game(&info))
        return false;
    currentRom = path;
    gameId = id;
    runningGame = true;
    paused = false;
    for (int i = 0; i < 2; ++i)
        retro_set_controller_port_device(i, RETRO_DEVICE_JOYPAD);
    retro_system_av_info av{};
    retro_get_system_av_info(&av);
    frameRate = av.timing.fps;
    openAudio(DWORD(std::round(av.timing.sample_rate)));
    auto *p = static_cast<unsigned char *>(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
    auto n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (p && n) {
        std::vector<unsigned char> saved;
        if (readBytes(savePath(L".sav"), saved, n) && saved.size() == n)
            memcpy(p, saved.data(), n);
        lastBattery.assign(p, p + n);
    }
    return true;
}
bool openGame(const fs::path &path, wstring &error) {
    std::vector<unsigned char> next;
    if (!readBytes(path, next, 64u << 20)) {
        error = L"无法读取游戏文件。请确认文件存在、已经解压，且小于 64 MB。";
        return false;
    }
    if (next.size() < 16 || memcmp(next.data(), "NES\x1a", 4)) {
        error = L"文件缺少 NES 卡带头。请选择解压后的 iNES 或 NES 2.0 游戏文件。";
        return false;
    }
    bool nes2 = (next[7] & 12) == 8;
    auto bankBytes = [&](unsigned lo, unsigned hi, unsigned unit) -> uint64_t {
        if (!nes2)
            return uint64_t(lo) * unit;
        if (hi < 15)
            return uint64_t((hi << 8) | lo) * unit;
        // No supported image exceeds the frontend's 64 MiB input limit.
        if ((lo >> 2) > 26)
            return uint64_t(1) << 32;
        return (uint64_t(1) << (lo >> 2)) * (2 * (lo & 3) + 1);
    };
    uint64_t prg = bankBytes(next[4], next[9] & 15, 16384), chr = bankBytes(next[5], next[9] >> 4, 8192);
    if (!prg || next.size() < 16 + ((next[6] & 4) ? 512 : 0) + prg + chr) {
        error = L"卡带数据不完整。请检查卡带头和文件长度。";
        return false;
    }
    auto id = identify(next);
    if (id.empty()) {
        error = L"无法识别游戏，未能建立存档标识。";
        return false;
    }
    if (!batterySave()) {
        error = L"当前游戏的电池存档写入失败。请检查用户数据目录的空间。";
        return false;
    }
    auto oldPath = currentRom;
    auto oldId = gameId;
    bool oldPaused = paused;
    std::vector<unsigned char> state, oldRom;
    auto oldW = frameW, oldH = frameH;
    std::vector<uint32_t> oldPixels;
    if (runningGame) {
        state.resize(retro_serialize_size());
        if (!retro_serialize(state.data(), state.size()))
            state.clear();
        oldRom.swap(cartridge);
        oldPixels.swap(pixels);
    }
    unload();
    cartridge.swap(next);
    if (mount(path, id))
        return true;
    error = L"模拟内核无法加载这张卡带。请检查游戏文件或卡带映射类型。";
    if (!oldRom.empty()) {
        cartridge.swap(oldRom);
        if (mount(oldPath, oldId)) {
            if (!state.empty())
                retro_unserialize(state.data(), state.size());
            frameW = oldW;
            frameH = oldH;
            pixels.swap(oldPixels);
            paused = oldPaused;
        }
    }
    return false;
}
void finishEngine() {
    unload();
    retro_deinit();
}
void frame() {
    retro_run();
}
void resetGame() {
    silence();
    clearKeys();
    retro_reset();
}
struct Snapshot {
    char magic[8];
    uint32_t width, height, coreBytes;
};
wstring saveSlot(bool load) {
    if (!runningGame)
        return L"请先打开游戏。";
    auto file = savePath(L"." + std::to_wstring(slot) + L".state");
    const char magic[8] = {'F', 'H', 'F', 'C', 'S', 'T', '1', 0};
    Snapshot s{};
    size_t n = retro_serialize_size();
    std::vector<unsigned char> data;
    if (!n || n > (16u << 20))
        return L"当前游戏无法使用即时存档。";
    if (load) {
        if (!readBytes(file, data, 24u << 20))
            return L"存档槽 " + std::to_wstring(slot) + L" 为空或无法读取。";
        if (data.size() < sizeof(s))
            return L"存档文件不完整。";
        memcpy(&s, data.data(), sizeof(s));
        if (memcmp(s.magic, magic, 8) || s.width > 1024 || s.height > 1024 || s.coreBytes != n ||
            data.size() != sizeof(s) + n + size_t(s.width) * s.height * 4)
            return L"存档损坏或与当前版本不兼容。";
        if (!retro_unserialize(data.data() + sizeof(s), n))
            return L"模拟内核无法读取此存档。";
        silence();
        clearKeys();
        frameW = s.width;
        frameH = s.height;
        pixels.resize(size_t(frameW) * frameH);
        if (!pixels.empty())
            memcpy(pixels.data(), data.data() + sizeof(s) + n, pixels.size() * 4);
        return L"";
    }
    memcpy(s.magic, magic, 8);
    s.width = frameW;
    s.height = frameH;
    s.coreBytes = uint32_t(n);
    data.resize(sizeof(s) + n + pixels.size() * 4);
    memcpy(data.data(), &s, sizeof(s));
    if (!retro_serialize(data.data() + sizeof(s), n))
        return L"无法生成即时存档。";
    if (!pixels.empty())
        memcpy(data.data() + sizeof(s) + n, pixels.data(), pixels.size() * 4);
    return atomicWrite(file, data.data(), data.size()) ? L"" : L"无法写入存档，请检查用户数据目录。";
}
