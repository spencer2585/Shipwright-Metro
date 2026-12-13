// Metro: Windows-only bits, kept apart from the game headers.
#ifdef _WIN32
#include <windows.h>
#include <cstdlib>

// Ask NVIDIA and AMD drivers for the graphics card over the integrated GPU.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// The game is leaving the screen: if our window has the keyboard, give it back to the
// app's window. Only the program in the foreground may do that, so the app can't take it
// back itself (Windows flashes its taskbar button instead).
void Metro_HandFocusBack() {
    const char* value = std::getenv("METRO_PARENT_HWND");
    if (value == nullptr || value[0] == '\0') {
        return;
    }
    HWND parent = reinterpret_cast<HWND>(static_cast<uintptr_t>(std::strtoull(value, nullptr, 0)));
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (fg != nullptr && pid == GetCurrentProcessId() && IsWindow(parent)) {
        SetForegroundWindow(parent);
    }
}
#else
void Metro_HandFocusBack() {
}
#endif
