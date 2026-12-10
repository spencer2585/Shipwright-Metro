#include "Metro.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <ship/Context.h>
#include <ship/debug/Console.h>

#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Notification/Notification.h"
#include "soh/ShipInit.hpp"

extern "C" {
#include <z64.h>
extern PlayState* gPlayState;
}

// Commands for the Metro app, sent over Sail as console commands. They run on the
// network thread, so they only record what to do; the game thread applies it.

static std::atomic<bool> sPaused{ false };
static bool sPauseApplied = false;
static std::mutex sNotifyMutex;
static std::deque<std::string> sNotifications;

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

static void OnFrame() {
    bool paused = sPaused.load();
    if (gPlayState != nullptr && (paused || sPauseApplied)) {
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
    COND_HOOK(OnGameFrameUpdate, true, OnFrame);
}

static RegisterShipInitFunc initFunc(RegisterMetro, {});
