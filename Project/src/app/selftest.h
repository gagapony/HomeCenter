#ifndef APP_SELFTEST_H
#define APP_SELFTEST_H

/* Drives the ui with synthetic touches (no viewer needed): page swipes, the
 * bottom scrub band, tap-vs-swipe, and the fullscreen/card-deck states.
 * Returns 0 on success. */
int selftest_run(void);

#endif
