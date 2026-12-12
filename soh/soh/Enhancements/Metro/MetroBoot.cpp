// Metro: starting a run's game without the title screen or file select.
//
// With METRO_AUTOPLAY=1 (set by the app), once the file select has loaded the run's seed
// it opens file 1: on the first launch it makes file 1 from the seed (named after
// METRO_PLAYER_NAME), every launch after that it loads it. The app also sets the boot
// sequence to the file select, so the title screen is skipped.
#include <cstdlib>
#include <cstring>
#include <string>

#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/ShipInit.hpp"
#include "soh/SaveManager.h"
#include "soh/ResourceManagerHelpers.h"

extern "C" {
#include <z64.h>
#include "functions.h"
#include "variables.h"
#include "src/overlays/gamestates/ovl_file_choose/file_choose.h"
uint8_t Randomizer_IsSpoilerLoaded();
SaveFileMetaInfo* Save_GetSaveMetaInfo(int fileNum);
}

static bool Env(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr && v[0] == '1';
}

// The NTSC file-select letters: A-Z from 0xAB, a-z from 0xC5, 0xDF is a blank.
static void NtscName(const char* name, u8 out[8]) {
    static const u8 link[8] = { 0xB6, 0xCD, 0xD2, 0xCF, 0xDF, 0xDF, 0xDF, 0xDF };
    int n = 0;
    for (const char* c = name; *c != '\0' && n < 8; c++) {
        if (*c >= 'A' && *c <= 'Z') {
            out[n++] = 0xAB + (*c - 'A');
        } else if (*c >= 'a' && *c <= 'z') {
            out[n++] = 0xC5 + (*c - 'a');
        }
    }
    if (n == 0) {
        memcpy(out, link, 8);
        return;
    }
    for (; n < 8; n++) {
        out[n] = 0xDF;
    }
}

static void OnFileChooseMain(void* gameState) {
    static bool done = false;
    FileChooseContext* fc = (FileChooseContext*)gameState;
    if (done || !Randomizer_IsSpoilerLoaded() || fc->menuMode != FS_MENU_MODE_CONFIG ||
        fc->configMode != CM_MAIN_MENU) {
        return;
    }
    done = true;

    SaveFileMetaInfo* meta = Save_GetSaveMetaInfo(0);
    if (!meta->valid) {
        // First launch: file 1 from the run's seed, as the name entry's "End" would.
        const char* name = std::getenv("METRO_PLAYER_NAME");
        if (ResourceMgr_GetGameRegion(0) == GAME_REGION_NTSC && gSaveContext.language != LANGUAGE_JPN) {
            NtscName(name != nullptr ? name : "", meta->playerName);
        } else {
            // Other regions spell names differently: keep the game's default.
            static const u8 pal[8] = { 0x15, 0x2C, 0x31, 0x2E, 0x3E, 0x3E, 0x3E, 0x3E };
            memcpy(meta->playerName, pal, 8);
        }
        fc->buttonIndex = 0;
        fc->questType[0] = QUEST_RANDOMIZER;
        gSaveContext.fileNum = 0;
        u16 dayTime = gSaveContext.dayTime;
        Sram_InitSave(fc);
        gSaveContext.dayTime = dayTime;
    } else if (meta->quest != QUEST_RANDOMIZER) {
        return; // not a randomizer file: leave it to the player
    }

    // Open file 1 (the file select's own loading step).
    fc->buttonIndex = 0;
    fc->selectedFileIndex = 0;
    fc->menuMode = FS_MENU_MODE_SELECT;
    fc->selectMode = SM_LOAD_GAME;
}

static void RegisterMetroBoot() {
    COND_HOOK(OnFileChooseMain, Env("METRO_AUTOPLAY"), OnFileChooseMain);
}

static RegisterShipInitFunc initFunc(RegisterMetroBoot, {});
