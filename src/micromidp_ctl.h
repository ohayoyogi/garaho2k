/*
 * This file is part of bananui-shell.
 *
 * Control of a running micromidp (Java ME) instance, so that the end/power key can offer
 * 終了 / 中断 / キャンセル while a MIDlet runs. The protocol (control FIFO, notifications,
 * the order of commands) is micromidp's docs/LINUX-DEVICE-LAUNCHER.md, "手順".
 *
 * The dialog itself is drawn by the input method (it owns the power key); this file is
 * only the conversation with the micromidp process. Opt-in: shell.ini [power] micromidp-dialog=true.
 */
#ifndef _MICROMIDP_CTL_H_
#define _MICROMIDP_CTL_H_

#include <glib.h>

/** app_id micromidp's Wayland window uses. */
#define MMCTL_APP_ID "micromidp"

/** Read the config and open the notification FIFO. Safe to call when disabled. */
void mmctl_init(void);
gboolean mmctl_enabled(void);

/** A micromidp is known to be running and nothing of ours is in progress. */
gboolean mmctl_dialog_available(void);
gboolean mmctl_is_suspended(void);

/** END pressed: stop input (input off, then freeze + display off); ready(data) once done. */
void mmctl_dialog_start(void (*ready)(gpointer data), gpointer data);
/** キャンセル: thaw, display on, input on. */
void mmctl_dialog_cancel(void);
/** 終了: exit, escalating to SIGTERM and SIGKILL if micromidp does not answer. */
void mmctl_dialog_exit(void);
/** 中断: thaw, pause, wait for pause done, freeze; done(data) afterwards. */
void mmctl_dialog_suspend(void (*done)(gpointer data), gpointer data);
/** The user re-opened the app: thaw, resume, display on, input on (if suspended). */
void mmctl_resume_if_suspended(void);

#endif
