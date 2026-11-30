/* libtam display-session example: link the session archive but make no
 * privileged call.  A real demo needs a claimed VT (VT_PROCESS handoff) and
 * an active logind session; the correct sequence is kept in comments below.
 * Build: cc -std=c17 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
 *            $(pkg-config --cflags --libs libtam-display-session) \
 *            -o session session.c
 */
#include <stdio.h>

#include <tam_display_session.h>

/* Address-only references keep the session archive really linked without
 * calling any of these functions. */
static int (*const session_device_addr)(const struct tam_display_session *) =
    tam_display_session_device;
static void (*const session_close_addr)(struct tam_display_session *) =
    tam_display_session_close;

int main(void)
{
    (void)session_device_addr;
    (void)session_close_addr;
    puts("A real demo needs a claimed VT and an active logind session.");
    return 0;
}

/*
 * Correct sequence for a real, privileged demo (do not run here):
 *
 *   struct tam_display_error error = {0};
 *   struct tam_vt vt = {0};
 *   struct tam_display_session *session = NULL;
 *
 *   if (tam_vt_open(&vt, &error) != TAM_DISPLAY_OK) return 1;
 *   if (tam_vt_claim(&vt, &error) != TAM_DISPLAY_OK) {
 *       tam_vt_close(&vt);
 *       return 1;
 *   }
 *   if (tam_display_session_open(&vt, 0, &session, &error) != TAM_DISPLAY_OK) {
 *       tam_vt_release(&vt, false, &error);
 *       tam_vt_close(&vt);
 *       return 1;
 *   }
 *   if (tam_display_session_check(session, &error) == TAM_DISPLAY_OK) {
 *       Bring an owned display state here; arm recovery before any write.
 *   }
 *   Restore owned display state first, then drop master and close:
 *   tam_display_session_close(session);
 *   Release the owned VT handoff only after restore and master drop:
 *   tam_vt_release(&vt, false, &error);
 *   tam_vt_close(&vt);
 */
