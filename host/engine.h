#pragma once
#include "model.h"
extern bool runningGame, paused;
extern fs::path currentRom;
extern double frameRate;
extern unsigned frameW, frameH;
extern std::vector<uint32_t> pixels;
void initEngine();
void finishEngine();
bool openGame(const fs::path &file, wstring &error);
void frame();
void silence();
void clearKeys();
void keyboard(UINT vk, bool down);
bool batterySave();
wstring saveSlot(bool load);
void resetGame();
