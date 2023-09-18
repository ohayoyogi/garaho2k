/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */

#define G_LOG_DOMAIN "bsh-notification"

#include "notification.h"

#include <bananui/bananui.h>
#include "layerwindow.h"

typedef struct _BshNotification
{
  GObject parent;

  bWindow *wnd;
  bCard *card;
  bContent *popup_icon;
  bContent *popup_summary;
  bContent *popup_body;
  unsigned int timeout;
} BshNotification;

G_DEFINE_TYPE (BshNotification, bsh_notification, G_TYPE_OBJECT);


static void
close_popup (gpointer data)
{
  BshNotification *self = data;

  self->timeout = 0;
  g_clear_pointer (&self->wnd, bDestroyWindow);
  g_clear_pointer (&self->card, bDestroyCard);
}


static int
render_notification (void *param, void *data)
{
  BshNotification *self = data;

  bRenderCard (self->wnd, self->card);
  if (!self->timeout && bAnimationComplete (self->card))
    self->timeout = g_idle_add_once (close_popup, self);

  return 1;
}


static void
fadeout_popup (gpointer data)
{
  BshNotification *self = data;

  self->timeout = 0;
  bFadeCard (self->card, 0, 0.2);
  bRequestFrame (self->wnd);
}


static void
bsh_notification_constructed (GObject *object)
{
  BshNotification *self = BSH_NOTIFICATION(object);
  bBox *boxes[3] = { 0 };

  self->wnd = bCreateLayerWindow ("bananui-shell notification",
                                  NULL, 0, 60, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                                  -30, 0, 0, 0,
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT,
                                  0, 0);
  self->card = bBuildCard (bDefaultTheme (NULL),
                           "shell notification popup",
                           3,
                           boxes);

  bFadeCard (self->card, 0, 0);
  bTranslateCard (self->card, -320, 0, 0);
  bFadeCard (self->card, 1, 0.2);
  bTranslateCard (self->card, 0, 0, 0.2);

  if (boxes[0])
    bAddContent (boxes[0], self->popup_icon = bCreateEmpty ());
  if (boxes[1])
    bAddContent (boxes[1], self->popup_summary = bCreateEmpty ());
  if (boxes[2])
    bAddContent (boxes[2], self->popup_body = bCreateEmpty ());

  bRegisterEventHandler(&self->wnd->redraw, render_notification, self);

  self->timeout = g_timeout_add_once (4000, fadeout_popup, self);
}


static void
bsh_notification_dispose (GObject *object)
{
  BshNotification *self = BSH_NOTIFICATION(object);

  if (self->timeout)
    g_source_remove (self->timeout);

  close_popup (self);
}


static void
bsh_notification_class_init (BshNotificationClass *klass)
{
  G_OBJECT_CLASS (klass)->constructed = bsh_notification_constructed;
  G_OBJECT_CLASS (klass)->dispose = bsh_notification_dispose;
}


static void
bsh_notification_init (BshNotification *self)
{
}


BshNotification *
bsh_notification_new (void)
{
  return g_object_new (BSH_TYPE_NOTIFICATION, NULL);
}


void
bsh_notification_set (BshNotification *self,
                      const char *summary,
                      const char *body,
                      const char *icon)
{
  if (!self->wnd)
    return;

  if (self->popup_summary) {
    if (summary[0])
      bSetText (self->popup_summary, summary);
    else
      bClearContent (self->popup_summary);
  }
  if (self->popup_body) {
    if (body[0])
      bSetText (self->popup_body, body);
    else
      bClearContent (self->popup_body);
  }
  if (self->popup_icon) {
    if (icon[0])
      bSetIcon (self->popup_icon, icon, 32);
    else
      bClearContent (self->popup_icon);
  }

  bRequestFrame(self->wnd);
}
