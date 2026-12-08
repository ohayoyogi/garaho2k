/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-softkeys.h - client for a shell-provided soft-key bar
 *
 * Some phone shells draw the soft-key labels themselves, at the bottom of
 * the screen, for whichever app has the focus. The protocol is line based
 * over the unix socket $XDG_RUNTIME_DIR/bananui-softkeys:
 *
 *   hello 1 <app-id>
 *   title <window title>
 *   labels <top-left>\t<top-right>\t<bottom-left>\t<bottom-right>
 *   clear
 *
 * Fields escape '\\', tab and newline as \\\\, \\t and \\n. When the socket is
 * missing, the browser draws its own bar instead. */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct _KbSoftkeys KbSoftkeys;

/* @changed is called when the connection comes or goes. */
KbSoftkeys *kb_softkeys_new (const char *app_id, const char *socket_path,
                             void (*changed) (gpointer data), gpointer data);
void        kb_softkeys_free (KbSoftkeys *sk);

void        kb_softkeys_set_title (KbSoftkeys *sk, const char *title);
void        kb_softkeys_set_labels (KbSoftkeys *sk, const char *tl, const char *tr,
                                    const char *bl, const char *br);
/* While not active, the labels are cleared so another app's show. */
void        kb_softkeys_set_active (KbSoftkeys *sk, gboolean active);
gboolean    kb_softkeys_connected (KbSoftkeys *sk);

/* Escapes one label; NULL if it cannot be sent (control characters). */
char       *kb_softkeys_escape (const char *label);
/* The full "labels ...\n" line, or NULL if it would exceed the limit. */
char       *kb_softkeys_labels_line (const char *tl, const char *tr,
                                     const char *bl, const char *br);

G_END_DECLS
