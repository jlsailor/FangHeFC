#pragma once
#include "model.h"

extern HWND libraryPanel;
bool createLibrary(HFONT titleFont, int dpi);
void scanLibrary();
void configureLibraryFolder();
void arrangeLibrary(bool visible, int footerHeight);
void focusLibrary();
bool libraryTextKey(const MSG &msg);
bool libraryNavigation(MSG &msg);

// Host entry points shared with the game window.
void openPath(const fs::path &path);
void showLibrary(bool show);
void runAction(Action action);
