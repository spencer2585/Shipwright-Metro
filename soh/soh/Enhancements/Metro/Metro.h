#pragma once

#ifdef __cplusplus
extern "C" {
#else
#include <stdbool.h>
#endif

// Metro: the game is being driven by the Metro cross-game randomizer app.
bool Metro_IsMuted(void);
// Called with every entrance Link takes (before SoH's own overrides) and where SoH's entrance
// shuffle sends it. One the app marked as a door into another game is reported over Sail.
void Metro_OnEntrance(int entrance, int target);

#ifdef __cplusplus
}
#endif
