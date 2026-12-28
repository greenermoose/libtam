#ifndef TAM_POWER_H
#define TAM_POWER_H

/* The computer's power profiles, as power-profiles-daemon (or another service
 * with its interface) offers them on the system bus. Part of libtam-dbus, not
 * frozen at 1.0. */

#include <stdbool.h>
#include <stddef.h>
#include "tam_loop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tam_power tam_power_t;

/* "power-saver", "balanced" and "performance". */
#define TAM_POWER_PROFILES 3

struct tam_power_profiles {
    char active[32];                    /* "" while not known */
    char names[TAM_POWER_PROFILES][32]; /* those offered, in the order above */
    size_t count;                       /* 0 while there is no service */
};

typedef void (*tam_power_fn)(void *data);

/* Follow the service on loop, which must outlive the result. changed is called
 * on the loop when the profiles differ from what was last read, never during
 * this call. A lost bus is reconnected. NULL when memory runs out. */
tam_power_t *tam_power_open(tam_loop_t *loop, tam_power_fn changed, void *data);
void tam_power_close(tam_power_t *power);
const struct tam_power_profiles *tam_power_current(const tam_power_t *power);
/* Read the profiles again. */
void tam_power_refresh(tam_power_t *power);
/* Ask for a profile. The service may ask the user to allow it. False when
 * nothing was sent: no service, another change under way, or an unknown name.
 * changed follows when the profile has changed. */
bool tam_power_set(tam_power_t *power, const char *profile);

#ifdef __cplusplus
}
#endif
#endif
