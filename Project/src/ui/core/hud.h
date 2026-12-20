#ifndef UI_CORE_HUD_H
#define UI_CORE_HUD_H

/* On-screen FPS HUD and the adb-triggered page self-test.
 *
 * Trigger file: /tmp/homectl.selftest
 *   on | start | 1   start the deterministic page sweep
 *   off | stop | 0   stop it
 *   toggle | empty   toggle
 * The file is consumed after it is read. */
void ui_hud_init(void);

#endif
