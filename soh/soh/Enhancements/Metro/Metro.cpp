#include "Metro.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <unordered_set>

#include <nlohmann/json.hpp>
#include <ship/Context.h>
#include <ship/debug/Console.h>

#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Notification/Notification.h"
#include "soh/ShipInit.hpp"
#include "soh/Network/Sail/Sail.h"
#include "soh/SaveManager.h"
#include "soh/Enhancements/randomizer/SeedContext.h"

extern "C" {
#include <z64.h>
#include "soh/Enhancements/randomizer/randomizer_grotto.h"
#include "soh/Enhancements/randomizer/randomizerTypes.h"
#include "functions.h"
#include "macros.h"
#include "variables.h"
extern PlayState* gPlayState;
}

// Commands for the Metro app, sent over Sail as console commands. They run on the
// network thread, so they only record what to do; the game thread applies it.

// randomizerInf word where the app keeps its received-item count.
#define METRO_COUNTER_WORD 34

static std::atomic<bool> sPaused{ false };
static bool sPauseApplied = false;
static std::mutex sNotifyMutex;
static std::deque<std::string> sNotifications;
static std::mutex sDoorMutex;
static std::unordered_set<int> sDoors;
static std::atomic<int> sWarp{ -1 };
static std::atomic<bool> sSaveRequested{ false };
// Link took a door into another game: let its fade-out play, then hold the game there,
// on a black screen, before the next scene loads (sHeld). The app warps him on from
// there, so the door's own destination is never shown.
static bool sLeaving = false;
static int sLeavingEntrance = -1;
static int sLeavingFrames = 0;
static bool sHeld = false;
static std::atomic<bool> sStatusRequested{ false };

extern "C" bool Metro_IsMuted(void) {
    return sPaused.load();
}

void Metro_HandFocusBack(); // MetroWin.cpp

// A whole number, or nothing: a bad argument must not throw on Sail's thread.
static bool ParseInt(const std::string& text, int& out) {
    try {
        size_t used = 0;
        out = std::stoi(text, &used, 0);
        return used == text.size();
    } catch (...) {
        return false;
    }
}

static bool IsEntrance(int index) {
    return (index >= 0 && index < ENTR_MAX) ||
           (index >= ENTRANCE_GROTTO_LOAD_START && index < ENTRANCE_GROTTO_EXIT_START + NUM_GROTTOS);
}

// The entrance to load for a warp, or -1 if it isn't one the game has.
static int ResolveWarp(int warp) {
    if (warp >= ENTRANCE_GROTTO_LOAD_START && warp < ENTRANCE_GROTTO_EXIT_START + NUM_GROTTOS) {
        warp = Grotto_OverrideSpecialEntrance(warp);
    }
    return warp >= 0 && warp < ENTR_MAX ? warp : -1;
}

static bool PauseHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                         std::string* output) {
    if (args.size() < 2) {
        return 1;
    }
    sPaused = args[1] != "0";
    if (sPaused) {
        Metro_HandFocusBack();
    }
    return 0;
}

static bool NotifyHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                          std::string* output) {
    std::string text;
    for (size_t i = 1; i < args.size(); i++) {
        text += (i > 1 ? " " : "") + args[i];
    }
    if (!text.empty()) {
        std::lock_guard<std::mutex> lock(sNotifyMutex);
        sNotifications.push_back(text);
    }
    return 0;
}

static bool DoorsHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                         std::string* output) {
    std::lock_guard<std::mutex> lock(sDoorMutex);
    sDoors.clear();
    bool ok = true;
    for (size_t i = 1; i < args.size(); i++) {
        int index;
        if (ParseInt(args[i], index) && IsEntrance(index)) {
            sDoors.insert(index);
        } else {
            ok = false;
        }
    }
    return !ok;
}

static bool WarpHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                        std::string* output) {
    if (args.size() < 2) {
        return 1;
    }
    int warp;
    if (!ParseInt(args[1], warp) || !IsEntrance(warp)) {
        return 1;
    }
    sWarp = warp;
    return 0;
}

static bool SaveHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                        std::string* output) {
    sSaveRequested = true;
    return 0;
}

static bool StatusHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                          std::string* output) {
    sStatusRequested = true;
    return 0;
}

static void SendHook(nlohmann::json hook) {
    if (Sail::Instance != nullptr && Sail::Instance->isConnected) {
        nlohmann::json payload;
        payload["id"] = 0;
        payload["type"] = "hook";
        payload["hook"] = hook;
        Sail::Instance->SendJsonToRemote(payload);
    }
}

// Same rules as SoH's autosave (Autosave.cpp).
static bool CanSave() {
    return GameInteractor::IsSaveLoaded(false) && SaveManager::Instance->SaveFile_Exist(gSaveContext.fileNum) &&
           gPlayState->sceneNum != SCENE_CHAMBER_OF_THE_SAGES && gPlayState->sceneNum != SCENE_CUTSCENE_MAP &&
           !(!CHECK_QUEST_ITEM(QUEST_SONG_TIME) && INV_CONTENT(ITEM_OCARINA_TIME) == ITEM_OCARINA_TIME);
}

// What's loaded, so the app can pick up after reconnecting without a reload.
static void SendStatus() {
    nlohmann::json hook;
    hook["type"] = "MetroStatus";
    bool loaded = GameInteractor::IsSaveLoaded(false);
    hook["loaded"] = loaded;
    if (loaded) {
        hook["fileNum"] = gSaveContext.fileNum;
        hook["seed"] = IS_RANDO ? Rando::Context::GetInstance()->GetSeedString() : "";
        hook["counter"] = gSaveContext.ship.randomizerInf[METRO_COUNTER_WORD];
        hook["sceneNum"] = gPlayState->sceneNum;
        hook["entrance"] = gSaveContext.entranceIndex;
    }
    SendHook(hook);
}

extern "C" void Metro_OnEntrance(int entrance, int target) {
    if (gPlayState == nullptr) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(sDoorMutex);
        if (!sDoors.contains(entrance)) {
            // Every other entrance too, for the app's map.
            SendHook({ { "type", "MetroEntrance" }, { "entrance", entrance }, { "target", target } });
            return;
        }
    }
    // The fade-out plays; OnFrame holds the game once it's black and tells the app.
    sLeaving = true;
    sLeavingEntrance = entrance;
    sLeavingFrames = 0;
}

static bool InTransition() {
    return gPlayState->transitionTrigger != TRANS_TRIGGER_OFF || gPlayState->transitionMode != TRANS_MODE_OFF;
}

// The fade-out of a scene change is done: the next update loads the next scene.
static bool FadedOut() {
    return gPlayState->transitionMode == TRANS_MODE_INSTANCE_RUNNING &&
           gPlayState->transitionTrigger != TRANS_TRIGGER_END &&
           gPlayState->transitionCtx.transitionType < TRANS_TYPE_MAX &&
           gPlayState->transitionCtx.isDone(&gPlayState->transitionCtx.data);
}

static void Hold(bool held) {
    sHeld = held;
    gPlayState->frameAdvCtx.enabled = held;
    sPauseApplied = held;
}

static void OnFrame() {
    if (sStatusRequested.exchange(false)) {
        SendStatus();
    }
    if (sSaveRequested.exchange(false)) {
        bool ok = CanSave();
        if (ok) {
            Play_PerformSave(gPlayState);
            // The file is written on SoH's save thread; answer once it's on disk (the
            // app may close SoH right after).
            SaveManager::Instance->ThreadPoolWait();
        }
        SendHook({ { "type", "MetroSaved" }, { "ok", ok } });
    }

    if (gPlayState != nullptr && sLeaving && (FadedOut() || (!InTransition() && ++sLeavingFrames > 2))) {
        // Black and about to load the door's own destination: hold here. (A transition
        // that isn't a fade gets through; then the game is held where it landed.)
        sLeaving = false;
        sPaused = true;
        Hold(true);
        Metro_HandFocusBack();
        SendHook({ { "type", "MetroDoor" }, { "entrance", sLeavingEntrance } });
    }

    if (gPlayState != nullptr && sHeld && InTransition()) {
        int warp = sWarp.exchange(-1);
        if (warp >= 0) {
            // Still black: load where Link arrives instead, and fade in there. (If that
            // isn't a real entrance, let go and the door's own destination loads.)
            // Some exits leave a respawn flag that would put Link at the old scene's spot.
            warp = ResolveWarp(warp);
            if (warp >= 0) {
                gSaveContext.respawnFlag = 0;
                gPlayState->nextEntranceIndex = warp;
                gSaveContext.nextTransitionType = TRANS_TYPE_FADE_BLACK;
            }
            sPaused = false;
            Hold(false);
        }
    }

    if (gPlayState != nullptr && !InTransition()) {
        int warp = ResolveWarp(sWarp.exchange(-1));
        if (warp >= 0) {
            sHeld = false;
            sPaused = false;
            gPlayState->frameAdvCtx.enabled = false;
            sPauseApplied = false;
            gSaveContext.respawnFlag = 0;
            gPlayState->nextEntranceIndex = warp;
            gPlayState->transitionTrigger = TRANS_TRIGGER_START;
            gPlayState->transitionType = TRANS_TYPE_FADE_BLACK;
            gSaveContext.nextTransitionType = TRANS_TYPE_FADE_BLACK;
        }
    }

    bool paused = sPaused.load();
    // Freeze only between transitions, so a transition that started never stalls halfway
    // (except while held on a door's black screen: only a warp lets go of that).
    if (gPlayState != nullptr && sHeld && InTransition()) {
        gPlayState->frameAdvCtx.enabled = true;
    } else if (gPlayState != nullptr && (paused || sPauseApplied) && (!paused || !InTransition())) {
        // Frame advance with no stepping freezes gameplay while the game keeps drawing.
        gPlayState->frameAdvCtx.enabled = paused;
        sPauseApplied = paused;
    }

    std::deque<std::string> pending;
    {
        std::lock_guard<std::mutex> lock(sNotifyMutex);
        pending.swap(sNotifications);
    }
    for (auto& text : pending) {
        Notification::Emit({ .message = text, .remainingTime = 5.0f });
    }
}

// Where Link arrived (the entrance tells rooms that share a scene apart).
static void OnTransitionEnd(int16_t sceneNum) {
    SendHook({ { "type", "MetroArrived" }, { "sceneNum", sceneNum }, { "entrance", gSaveContext.entranceIndex } });
}

static void RegisterMetro() {
    auto console = Ship::Context::GetRawInstance()->GetConsole();
    console->AddCommand("metro_pause", { PauseHandler,
                                         "Metro: freeze (1) or resume (0) gameplay and sound",
                                         { { "paused", Ship::ArgumentType::NUMBER } } });
    console->AddCommand("metro_notify", { NotifyHandler,
                                          "Metro: show a notification",
                                          { { "text", Ship::ArgumentType::TEXT } } });
    console->AddCommand("metro_doors", { DoorsHandler,
                                         "Metro: entrances that lead into another game (replaces the list)",
                                         { { "entrances", Ship::ArgumentType::TEXT, true } } });
    console->AddCommand("metro_warp", { WarpHandler,
                                        "Metro: take Link to an entrance (and resume)",
                                        { { "entrance", Ship::ArgumentType::NUMBER } } });
    console->AddCommand("metro_save", { SaveHandler, "Metro: save the game now (if it can be saved)", {} });
    console->AddCommand("metro_status", { StatusHandler, "Metro: report what's loaded", {} });
    COND_HOOK(OnGameFrameUpdate, true, OnFrame);
    COND_HOOK(OnTransitionEnd, true, OnTransitionEnd);
}

static RegisterShipInitFunc initFunc(RegisterMetro, {});
