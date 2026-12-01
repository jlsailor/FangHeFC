#include <libretro.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#define WEB(name) __attribute__((export_name(#name)))
/* The browser host opens no WASI descriptors. ROM and SRAM live in memory. */
int __wrap_close(int fd) {
    (void)fd;
    errno = EBADF;
    return -1;
}
static struct retro_game_info_ext game;
static struct retro_system_av_info av;
static uint32_t rgba[256 * 256];
static int16_t samples[4096 * 2];
static unsigned width, height, sound_frames;
static uint16_t pads[2];

static bool environment(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
        return true;
    case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT:
        *(const struct retro_game_info_ext **)data = &game;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    default:
        return false;
    }
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data || !w || !h || w > 256 || h > 256 || pitch < w * 4)
        return;
    width = w;
    height = h;
    for (unsigned y = 0; y < h; y++) {
        const uint32_t *row = (const uint32_t *)((const uint8_t *)data + y * pitch);
        for (unsigned x = 0; x < w; x++) {
            uint32_t c = row[x];
            rgba[y * w + x] = 0xff000000u | ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255);
        }
    }
}
static size_t audio(const int16_t *data, size_t count) {
    size_t n = count < 4096 - sound_frames ? count : 4096 - sound_frames;
    memcpy(samples + 2 * sound_frames, data, n * 2 * sizeof(int16_t));
    sound_frames += n;
    return count;
}
static void sample(int16_t l, int16_t r) {
    int16_t pair[2] = {l, r};
    audio(pair, 1);
}
static void poll(void) {}
static int16_t input(unsigned p, unsigned dev, unsigned index, unsigned id) {
    if (p >= 2 || dev != RETRO_DEVICE_JOYPAD || index)
        return 0;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
        return (int16_t)pads[p];
    return id < 16 && (pads[p] & (1u << id));
}
/* Each cartridge owns a fresh WASM instance and retains its ROM in linear memory. */
WEB(start) int start(const uint8_t *rom, size_t n) {
    if (n < 16 || memcmp(rom, "NES\032", 4))
        return 0;
    struct retro_game_info info = {"game.nes", rom, n, NULL};
    game.full_path = "game.nes";
    game.dir = ".";
    game.name = "game";
    game.ext = "nes";
    game.data = rom;
    game.size = n;
    game.persistent_data = true;
    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_set_audio_sample(sample);
    retro_set_audio_sample_batch(audio);
    retro_init();
    if (!retro_load_game(&info))
        return 0;
    for (unsigned i = 0; i < 2; ++i)
        retro_set_controller_port_device(i, RETRO_DEVICE_JOYPAD);
    retro_get_system_av_info(&av);
    return 1;
}
WEB(reset) void reset(void) {
    retro_reset();
}
WEB(frame) void frame(uint16_t one, uint16_t two) {
    pads[0] = one;
    pads[1] = two;
    sound_frames = 0;
    retro_run();
}
WEB(fps) double fps(void) { return av.timing.fps; }
WEB(rate) double rate(void) { return av.timing.sample_rate; }
WEB(video_ptr) const void *video_ptr(void) { return rgba; }
WEB(video_w) unsigned video_w(void) { return width; }
WEB(video_h) unsigned video_h(void) { return height; }
WEB(audio_ptr) const void *audio_ptr(void) { return samples; }
WEB(audio_n) unsigned audio_n(void) { return sound_frames; }
WEB(state_size) size_t state_size(void) { return retro_serialize_size(); }
WEB(save) int save(void *dest, size_t n) { return retro_serialize(dest, n); }
WEB(restore) int restore(const void *src, size_t n) { return retro_unserialize(src, n); }
WEB(sram_ptr) void *sram_ptr(void) { return retro_get_memory_data(RETRO_MEMORY_SAVE_RAM); }
WEB(sram_size) size_t sram_size(void) { return retro_get_memory_size(RETRO_MEMORY_SAVE_RAM); }
