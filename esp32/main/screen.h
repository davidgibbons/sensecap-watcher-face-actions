// The round touch screen: confirmation ring, action buttons and the training menu.
#pragma once

void screen_init(void);
// Main task, every ~40 ms: advances timeouts and redraws from app state.
void screen_update(void);
