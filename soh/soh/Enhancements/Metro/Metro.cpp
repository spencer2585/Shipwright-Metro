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

extern "C" {
#include <z64.h>
#include "soh/Enhancements/randomizer/randomizer_grotto.h"
#include "soh/Enhancements/randomizer/randomizerTypes.h"
#include "variables.h"
extern PlayState* gPlayState;
}

// Commands for the Metro app, sent over Sail as console commands. They run on the
// network thread, so they only record what to do; the game thread applies it.

static std::atomic<bool> sPaused{ false };
static bool sPauseApplied = false;
static std::mutex sNotifyMutex;
static std::deque<std::string> sNotifications;
static std::mutex sDoorMutex;
static std::unordered_set<int> sDoors;
static std::atomic<int> sWarp{ -1 };

extern "C" bool Metro_IsMuted(void) {
    return sPaused.load();
}

static bool PauseHandler(std::shared_ptr<Ship::Console> console, const std::vector<std::string>& args,
                         std::string* output) {
    if (args.size() < 2) {
        return 1;
    }
    sPaused = args[1] != "0";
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

extern "C" void Metro_OnEntrance(int entrance) {
    if (gPlayState == nullptr) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(sDoorMutex);
        if (!sDoors.contains(entrance)) {
            return;
        }
    }
    // The vanilla transition still plays (hidden behind the other game); the game freezes
    // once it's done, and the app brings Link back with metro_warp.
    sPaused = true;
    if (Sail::Instance != nullptr && Sail::Instance->isConnected) {
        nlohmann::json payload;
        payload["id"] = 0;
        payload["type"] = "hook";
        payload["hook"]["type"] = "MetroDoor";
        payload["hook"]["entrance"] = entrance;
        Sail::Instance->SendJsonToRemote(payload);
    }
}

static bool InTransition() {
    return gPlayState->transitionTrigger != TRANS_TRIGGER_OFF || gPlayState->transitionMode != TRANS_MODE_OFF;
}

static void OnFrame() {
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
    COND_HOOK(OnGameFrameUpdate, true, OnFrame);
}

static RegisterShipInitFunc initFunc(RegisterMetro, {});
