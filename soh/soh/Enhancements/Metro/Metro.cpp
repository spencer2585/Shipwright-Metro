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
static std::atomic<bool> sStatusRequested{ false };

extern "C" bool Metro_IsMuted(void) {
    return sPaused.load();
}

void Metro_HandFocusBack(); // MetroWin.cpp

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
    for (size_t i = 1; i < args.size(); i++) {
        sDoors.insert(std::stoi(args[i], nullptr, 0));
    }
    return 0;
}

static bool WarpHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                        std::string* output) {
    if (args.size() < 2) {
        return 1;
    }
    sWarp = std::stoi(args[1], nullptr, 0);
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
    // The vanilla transition still plays (hidden behind the other game); the game freezes
    // once it's done, and the app brings Link back with metro_warp.
    sPaused = true;
    Metro_HandFocusBack();
    SendHook({ { "type", "MetroDoor" }, { "entrance", entrance } });
}

static bool InTransition() {
    return gPlayState->transitionTrigger != TRANS_TRIGGER_OFF || gPlayState->transitionMode != TRANS_MODE_OFF;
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

    if (gPlayState != nullptr && !InTransition()) {
        int warp = sWarp.exchange(-1);
        if (warp >= 0) {
            sPaused = false;
            gPlayState->frameAdvCtx.enabled = false;
            sPauseApplied = false;
            if (warp >= ENTRANCE_GROTTO_LOAD_START && warp < ENTRANCE_GROTTO_EXIT_START + NUM_GROTTOS) {
                warp = Grotto_OverrideSpecialEntrance(warp);
            }
            gPlayState->nextEntranceIndex = warp;
            gPlayState->transitionTrigger = TRANS_TRIGGER_START;
            gPlayState->transitionType = TRANS_TYPE_FADE_BLACK;
            gSaveContext.nextTransitionType = TRANS_TYPE_FADE_BLACK;
        }
    }

    bool paused = sPaused.load();
    // Freeze only between transitions, so a transition that started never stalls halfway.
    if (gPlayState != nullptr && (paused || sPauseApplied) && (!paused || !InTransition())) {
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
