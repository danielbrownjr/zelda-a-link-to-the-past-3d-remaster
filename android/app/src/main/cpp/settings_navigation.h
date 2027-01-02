#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Only the game thread may inspect or change the actual settings page.
// Lowest three bits encode open, binding capture, and overwrite confirmation.
unsigned Hd2dSettings_Navigation(void);
void SettingsNavigation_Frame(bool ready, void (*dispatch)(int key, int cmd));

// A single completed menu click, tied to one presentation of one page.
// This channel cannot dispatch gameplay buttons or command IDs.
uint64_t SettingsNavigation_State(void);
bool SettingsNavigation_Post(uint64_t token, int control);
void SettingsNavigation_Interrupt(void);

#ifdef __cplusplus
}
#endif
