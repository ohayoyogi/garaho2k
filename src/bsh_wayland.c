/*
 * Based on src/phosh-wayland.c from phosh
 *
 * Copyright (C) 2018 Purism SPC
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#define G_LOG_DOMAIN "bsh-wayland"

#include "bsh_wayland.h"

#include <bananui/display.h>

/**
 * BshWayland:
 *
 * A wayland registry listener
 *
 * The #BshWayland singleton is responsible for listening to wayland
 * registry events registering the objects that show up there to make
 * them available to other classes.
 */

enum {
  BSH_WAYLAND_PROP_0,
  BSH_WAYLAND_PROP_WL_OUTPUTS,
  BSH_WAYLAND_PROP_SEAT_CAPABILITIES,
  BSH_WAYLAND_PROP_LAST_PROP,
};
static GParamSpec *props[BSH_WAYLAND_PROP_LAST_PROP];

struct _BshWayland {
  GObject parent;

  struct org_kde_kwin_idle *idle_manager;
  struct phosh_private *phosh_private;
  uint32_t phosh_private_version;
  struct zwp_input_method_manager_v2 *zwp_input_method_manager_v2;
  struct zwp_virtual_keyboard_manager_v1 *zwp_virtual_keyboard_manager_v1;
  struct zwlr_virtual_pointer_manager_v1 *zwlr_virtual_pointer_manager_v1;
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_seat *wl_seat;
  struct xdg_wm_base *xdg_wm_base;
  struct zwlr_foreign_toplevel_manager_v1 *zwlr_foreign_toplevel_manager_v1;
  struct zwlr_gamma_control_manager_v1 *zwlr_gamma_control_manager_v1;
  struct zwlr_input_inhibit_manager_v1 *input_inhibit_manager;
  struct zwlr_layer_shell_v1 *layer_shell;
  struct zwlr_output_manager_v1 *zwlr_output_manager_v1;
  struct zwlr_output_power_manager_v1 *zwlr_output_power_manager_v1;
  struct zxdg_output_manager_v1 *zxdg_output_manager_v1;
  struct zwlr_screencopy_manager_v1 *zwlr_screencopy_manager_v1;
  struct zphoc_layer_shell_effects_v1 *zphoc_layer_shell_effects_v1;
  struct wl_shm *wl_shm;
  GHashTable *wl_outputs;
  BshWaylandSeatCapabilities seat_capabilities;
};

G_DEFINE_TYPE (BshWayland, bsh_wayland, G_TYPE_OBJECT)


static void
registry_handle_global (void *data,
                        struct wl_registry *registry,
                        uint32_t name,
                        const char *interface,
                        uint32_t version)
{
  BshWayland *self = data;
  struct wl_output *output;

  if (!strcmp (interface, "phosh_private")) {
    self->phosh_private = wl_registry_bind (
      registry,
      name,
      &phosh_private_interface,
      MIN(6, version));
    self->phosh_private_version = version;
  } else if (!strcmp (interface, zphoc_layer_shell_effects_v1_interface.name)) {
    self->zphoc_layer_shell_effects_v1 = wl_registry_bind (
      registry,
      name,
      &zphoc_layer_shell_effects_v1_interface,
      1);
  } else if (!strcmp (interface, zwlr_layer_shell_v1_interface.name)) {
    self->layer_shell = wl_registry_bind (
      registry,
      name,
      &zwlr_layer_shell_v1_interface,
      2);
  } else if (!strcmp (interface, "wl_output")) {
    output = wl_registry_bind (
      registry,
      name,
      &wl_output_interface, 2);
    g_debug ("Got new output %p", output);
    g_hash_table_insert (self->wl_outputs, GINT_TO_POINTER (name), output);
    g_object_notify_by_pspec (G_OBJECT (self), props[BSH_WAYLAND_PROP_WL_OUTPUTS]);
  } else if (!strcmp (interface, "org_kde_kwin_idle")) {
    self->idle_manager = wl_registry_bind (
      registry,
      name,
      &org_kde_kwin_idle_interface,
      1);
  } else if (!strcmp(interface, "wl_seat")) {
    self->wl_seat = wl_registry_bind(
      registry, name, &wl_seat_interface,
      1);
  } else if (!strcmp(interface, "wl_shm")) {
    self->wl_shm = wl_registry_bind(
      registry, name, &wl_shm_interface,
      1);
  } else if (!strcmp(interface, zwlr_input_inhibit_manager_v1_interface.name)) {
    self->input_inhibit_manager = wl_registry_bind(
      registry,
      name,
      &zwlr_input_inhibit_manager_v1_interface,
      1);
  } else if (!strcmp(interface, xdg_wm_base_interface.name)) {
    self->xdg_wm_base = wl_registry_bind(
      registry,
      name,
      &xdg_wm_base_interface,
      1);
  } else if (!strcmp(interface, zwlr_gamma_control_manager_v1_interface.name)) {
    self->zwlr_gamma_control_manager_v1 = wl_registry_bind(
      registry,
      name,
      &zwlr_gamma_control_manager_v1_interface,
      1);
  } else  if (!strcmp (interface, zxdg_output_manager_v1_interface.name)) {
    self->zxdg_output_manager_v1 = wl_registry_bind(
      registry,
      name,
      &zxdg_output_manager_v1_interface,
      2);
  } else if (!strcmp (interface, zwlr_output_manager_v1_interface.name)) {
    self->zwlr_output_manager_v1 = wl_registry_bind(
      registry,
      name,
      &zwlr_output_manager_v1_interface,
      MIN(2, version));
  } else  if (!strcmp (interface, zwlr_output_power_manager_v1_interface.name)) {
    self->zwlr_output_power_manager_v1 = wl_registry_bind(
      registry,
      name,
      &zwlr_output_power_manager_v1_interface,
      1);
  } else if (!strcmp (interface, zwlr_foreign_toplevel_manager_v1_interface.name)) {
    self->zwlr_foreign_toplevel_manager_v1 = wl_registry_bind(
      registry,
      name,
      &zwlr_foreign_toplevel_manager_v1_interface,
      2);
  } else if (!strcmp (interface, zwlr_screencopy_manager_v1_interface.name)) {
    self->zwlr_screencopy_manager_v1 = wl_registry_bind (
      registry,
      name,
      &zwlr_screencopy_manager_v1_interface,
      2);
  } else if (!strcmp (interface, zwp_input_method_manager_v2_interface.name)) {
    self->zwp_input_method_manager_v2 = wl_registry_bind (
      registry,
      name,
      &zwp_input_method_manager_v2_interface,
      1);
  } else if (!strcmp (interface, zwp_virtual_keyboard_manager_v1_interface.name)) {
    self->zwp_virtual_keyboard_manager_v1 = wl_registry_bind (
      registry,
      name,
      &zwp_virtual_keyboard_manager_v1_interface,
      1);
  } else if (!strcmp (interface, zwlr_virtual_pointer_manager_v1_interface.name)) {
    self->zwlr_virtual_pointer_manager_v1 = wl_registry_bind (
      registry,
      name,
      &zwlr_virtual_pointer_manager_v1_interface,
      2);
  }
}


static void
registry_handle_global_remove (void *data,
                               struct wl_registry *registry,
                               uint32_t name)
{
  BshWayland *self = data;
  struct wl_output *wl_output;

  wl_output = g_hash_table_lookup (self->wl_outputs, GINT_TO_POINTER (name));
  if (wl_output) {
    g_debug ("Output %d removed", name);
    g_hash_table_remove (self->wl_outputs, GINT_TO_POINTER (name));
    g_object_notify_by_pspec (G_OBJECT (self), props[BSH_WAYLAND_PROP_WL_OUTPUTS]);
  } else {
    g_warning ("Global %d removed but not handled", name);
  }
}


static const struct wl_registry_listener registry_listener = {
  registry_handle_global,
  registry_handle_global_remove
};


static void
bsh_wayland_get_property (GObject *object,
                            guint property_id,
                            GValue *value,
                            GParamSpec *pspec)
{
  BshWayland *self = BSH_WAYLAND (object);

  switch (property_id) {
  case BSH_WAYLAND_PROP_WL_OUTPUTS:
    g_value_set_boxed (value, self->wl_outputs);
    break;
  case BSH_WAYLAND_PROP_SEAT_CAPABILITIES:
    g_value_set_flags (value, self->seat_capabilities);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
seat_handle_capabilities (void *data,
                         struct wl_seat *wl_seat,
                         uint32_t capabilities)
{
  BshWayland *self = BSH_WAYLAND (data);

  if (self->seat_capabilities != capabilities) {
    g_debug ("Seat capabilities: %d", capabilities);
    self->seat_capabilities = capabilities;
    g_object_notify_by_pspec (G_OBJECT (self), props[BSH_WAYLAND_PROP_SEAT_CAPABILITIES]);
  }
}


static void
seat_handle_name (void *data,
                  struct wl_seat *wl_seat,
                  const char *name)
{
  /* nothing to do */
}


static const struct wl_seat_listener seat_listener =
{
  seat_handle_capabilities,
  seat_handle_name,
};


static void
bsh_wayland_constructed (GObject *object)
{
  BshWayland *self = BSH_WAYLAND (object);
  guint num_outputs;
  bDisplay *b_display;

  G_OBJECT_CLASS (bsh_wayland_parent_class)->constructed (object);

  b_display = bGetDefaultDisplay ();
  self->display = bGetWaylandDisplay (b_display);

  if (self->display == NULL) {
      g_error ("Failed to get display: %m\n");
  }

  self->registry = wl_display_get_registry (self->display);
  wl_registry_add_listener (self->registry, &registry_listener, self);

  /* Wait until we have been notified about the wayland globals we require */
  bsh_wayland_roundtrip (self);
  num_outputs = g_hash_table_size(self->wl_outputs);
  if (!num_outputs || !self->layer_shell || !self->idle_manager ||
      !self->input_inhibit_manager || !self->xdg_wm_base ||
      !self->zxdg_output_manager_v1 ||
      !self->zphoc_layer_shell_effects_v1) {
    g_error ("Wayland compositor lacks needed globals\n"
             "outputs: %d, layer_shell: %p, idle_manager: %p, "
             "inhibit: %p, xdg_wm: %p, "
             "xdg_output: %p, wlr_output_manager: %p, "
             "wlr_foreign_toplevel_manager: %p, "
             "zphoc_layer_shell_effects_v1: %p"
             "\n",
             num_outputs, self->layer_shell, self->idle_manager,
             self->input_inhibit_manager, self->xdg_wm_base,
             self->zxdg_output_manager_v1,
             self->zwlr_output_manager_v1,
             self->zwlr_foreign_toplevel_manager_v1,
             self->zphoc_layer_shell_effects_v1);
  }
  if (!self->phosh_private) {
    g_info ("Could not find phosh private interface, disabling some features");
  }

  wl_seat_add_listener (self->wl_seat, &seat_listener, self);
}


static void
bsh_wayland_dispose (GObject *object)
{
  BshWayland *self = BSH_WAYLAND (object);

  g_clear_pointer (&self->idle_manager, org_kde_kwin_idle_destroy);
  g_clear_pointer (&self->input_inhibit_manager, &zwlr_input_inhibit_manager_v1_destroy);
  g_clear_pointer (&self->layer_shell, &zwlr_layer_shell_v1_destroy);
  g_clear_pointer (&self->phosh_private, phosh_private_destroy);
  g_clear_pointer (&self->registry, wl_registry_destroy);
  g_clear_pointer (&self->wl_seat, wl_seat_destroy);
  g_clear_pointer (&self->wl_shm, wl_shm_destroy);
  g_clear_pointer (&self->xdg_wm_base, xdg_wm_base_destroy);
  g_clear_pointer (&self->zwlr_foreign_toplevel_manager_v1,
                   zwlr_foreign_toplevel_manager_v1_destroy);
  g_clear_pointer (&self->zwlr_gamma_control_manager_v1, zwlr_gamma_control_manager_v1_destroy);
  g_clear_pointer (&self->zwlr_output_manager_v1, zwlr_output_manager_v1_destroy);
  g_clear_pointer (&self->zwlr_output_power_manager_v1, zwlr_output_power_manager_v1_destroy);
  g_clear_pointer (&self->zwlr_screencopy_manager_v1, zwlr_screencopy_manager_v1_destroy);
  g_clear_pointer (&self->zwp_input_method_manager_v2, zwp_input_method_manager_v2_destroy);
  g_clear_pointer (&self->zwp_virtual_keyboard_manager_v1, zwp_virtual_keyboard_manager_v1_destroy);
  g_clear_pointer (&self->zxdg_output_manager_v1, zxdg_output_manager_v1_destroy);
  g_clear_pointer (&self->zphoc_layer_shell_effects_v1, zphoc_layer_shell_effects_v1_destroy);

  g_clear_pointer (&self->wl_outputs, g_hash_table_destroy);

  G_OBJECT_CLASS (bsh_wayland_parent_class)->dispose (object);
}


static void
bsh_wayland_class_init (BshWaylandClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->constructed = bsh_wayland_constructed;
  object_class->dispose = bsh_wayland_dispose;

  object_class->get_property = bsh_wayland_get_property;

  props[BSH_WAYLAND_PROP_WL_OUTPUTS] =
    g_param_spec_boxed ("wl-outputs",
                        "Wayland Outputs",
                        "The currently known wayland outputs",
                        G_TYPE_HASH_TABLE,
                        G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

  props[BSH_WAYLAND_PROP_SEAT_CAPABILITIES] =
    g_param_spec_flags ("seat-capabilities",
                        "Seat capabilities",
                        "The current seat capabilities",
                        BSH_TYPE_WAYLAND_SEAT_CAPABILITIES,
                        BSH_WAYLAND_SEAT_CAPABILITY_NONE,
                        G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, BSH_WAYLAND_PROP_LAST_PROP, props);
}


static void
output_destroy (gpointer data)
{
  struct wl_output *output = data;

  wl_output_destroy (output);
}


static void
bsh_wayland_init (BshWayland *self)
{
  self->wl_outputs = g_hash_table_new_full (g_direct_hash,g_direct_equal, NULL, output_destroy);
}


BshWayland *
bsh_wayland_get_default (void)
{
  static BshWayland *instance;

  if (instance == NULL) {
    instance = g_object_new (BSH_TYPE_WAYLAND, NULL);
    g_object_add_weak_pointer (G_OBJECT (instance), (gpointer *)&instance);
  }
  return instance;
}


struct zwlr_layer_shell_v1 *
bsh_wayland_get_zwlr_layer_shell_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->layer_shell;
}


struct zwlr_gamma_control_manager_v1*
bsh_wayland_get_zwlr_gamma_control_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwlr_gamma_control_manager_v1;
}


struct wl_seat*
bsh_wayland_get_wl_seat (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->wl_seat;
}


struct xdg_wm_base*
bsh_wayland_get_xdg_wm_base (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->xdg_wm_base;
}


struct zwlr_input_inhibit_manager_v1*
bsh_wayland_get_zwlr_input_inhibit_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->input_inhibit_manager;
}


struct org_kde_kwin_idle*
bsh_wayland_get_org_kde_kwin_idle (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->idle_manager;
}


struct phosh_private*
bsh_wayland_get_phosh_private (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->phosh_private;
}


uint32_t
bsh_wayland_get_phosh_private_version (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), 0);

  return self->phosh_private_version;
}


struct wl_shm*
bsh_wayland_get_wl_shm (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->wl_shm;
}


struct zxdg_output_manager_v1*
bsh_wayland_get_zxdg_output_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

   return self->zxdg_output_manager_v1;
}


struct zwlr_output_manager_v1*
bsh_wayland_get_zwlr_output_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwlr_output_manager_v1;
}

struct zwlr_output_power_manager_v1*
bsh_wayland_get_zwlr_output_power_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwlr_output_power_manager_v1;
}

struct zwlr_foreign_toplevel_manager_v1*
bsh_wayland_get_zwlr_foreign_toplevel_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwlr_foreign_toplevel_manager_v1;
}


struct zwlr_screencopy_manager_v1*
bsh_wayland_get_zwlr_screencopy_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwlr_screencopy_manager_v1;
}

struct zwp_input_method_manager_v2*
bsh_wayland_get_zwp_input_method_manager_v2 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwp_input_method_manager_v2;
}

struct zwp_virtual_keyboard_manager_v1*
bsh_wayland_get_zwp_virtual_keyboard_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwp_virtual_keyboard_manager_v1;
}

struct zwlr_virtual_pointer_manager_v1*
bsh_wayland_get_zwlr_virtual_pointer_manager_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zwlr_virtual_pointer_manager_v1;
}


/**
 * bsh_wayland_get_wl_outputs:
 * @self: The #BshWayland singleton
 *
 * Returns: (transfer none): A list of outputs as a #GHashTable
 * keyed by the output's name with wl_output's as values.
 */
GHashTable *
bsh_wayland_get_wl_outputs (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->wl_outputs;
}

gboolean
bsh_wayland_has_wl_output (BshWayland *self, struct wl_output *wl_output)
{
  GHashTableIter iter;
  gpointer key, value;

  g_return_val_if_fail (BSH_IS_WAYLAND (self), FALSE);

  g_hash_table_iter_init (&iter, self->wl_outputs);
  while (g_hash_table_iter_next (&iter, &key, &value)) {
    if ((struct wl_output *) value == wl_output)
      return TRUE;
  }
  return FALSE;
}


void
bsh_wayland_roundtrip (BshWayland *self)
{
  g_return_if_fail (BSH_IS_WAYLAND (self));

  wl_display_roundtrip(self->display);
}


BshWaylandSeatCapabilities
bsh_wayland_get_seat_capabilities (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), BSH_WAYLAND_SEAT_CAPABILITY_NONE);

  return self->seat_capabilities;
}


struct zphoc_layer_shell_effects_v1 *
bsh_wayland_get_zphoc_layer_shell_effects_v1 (BshWayland *self)
{
  g_return_val_if_fail (BSH_IS_WAYLAND (self), NULL);

  return self->zphoc_layer_shell_effects_v1;
}
