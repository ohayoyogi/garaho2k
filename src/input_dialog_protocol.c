#include "input_dialog_protocol.h"
#include <errno.h>
#include <string.h>

static gboolean parse_uint(const char *s, guint64 max, guint64 *out)
{
  char *end;
  guint64 n;
  if (!*s || !g_ascii_isdigit(*s)) return FALSE;
  for (const char *p = s; *p; p++) if (!g_ascii_isdigit(*p)) return FALSE;
  errno = 0;
  n = g_ascii_strtoull(s, &end, 10);
  if (errno || *end || n > max) return FALSE;
  *out = n;
  return TRUE;
}

static char *unescape(const char *s)
{
  GString *out = g_string_new(NULL);
  for (; *s; s++) {
    if (*s == '\\') {
      s++;
      if (*s == 'n') g_string_append_c(out, '\n');
      else if (*s == 't') g_string_append_c(out, '\t');
      else if (*s == '\\') g_string_append_c(out, '\\');
      else { g_string_free(out, TRUE); return NULL; }
    } else g_string_append_c(out, *s);
  }
  if (!g_utf8_validate(out->str, -1, NULL)) { g_string_free(out, TRUE); return NULL; }
  return g_string_free(out, FALSE);
}

char *input_dialog_escape(const char *text)
{
  GString *s = g_string_new(NULL);
  for (const char *p = text; *p; p++) {
    if (*p == '\\') g_string_append(s, "\\\\");
    else if (*p == '\n') g_string_append(s, "\\n");
    else if (*p == '\t') g_string_append(s, "\\t");
    else g_string_append_c(s, *p);
  }
  return g_string_free(s, FALSE);
}

void input_dialog_request_clear(InputDialogRequest *r)
{
  g_free(r->purpose); g_free(r->hints); g_free(r->title); g_free(r->text);
  *r = (InputDialogRequest){0};
}

gboolean input_dialog_parse_edit(const char *line, InputDialogRequest *r)
{
  g_auto(GStrv) fields = NULL, words = NULL, hints = NULL;
  guint64 id, maxlen;
  static const char *purposes[] = {"any", "email", "number", "phone", "url", "decimal", NULL};
  static const char *allowed_hints[] = {"password", "sensitive", "no-predict", "caps-sentence", "caps-word", "caps-all", NULL};
  *r = (InputDialogRequest){0};
  if (strlen(line) > 8191 || !g_utf8_validate(line, -1, NULL) || strchr(line, '\n') || strchr(line, '\r')) return FALSE;
  fields = g_strsplit(line, "\t", -1);
  if (g_strv_length(fields) != 3) return FALSE;
  words = g_strsplit(fields[0], " ", -1);
  if (g_strv_length(words) != 5 || strcmp(words[0], "edit") ||
      !parse_uint(words[1], G_MAXUINT64, &id) ||
      !g_strv_contains(purposes, words[2]) ||
      !parse_uint(words[4], G_MAXUINT, &maxlen)) return FALSE;
  if (strcmp(words[3], "-")) {
    hints = g_strsplit(words[3], ",", -1);
    for (guint i = 0; hints[i]; i++) if (!g_strv_contains(allowed_hints, hints[i])) return FALSE;
  }
  r->title = unescape(fields[1]); r->text = unescape(fields[2]);
  if (!r->title || !r->text) { input_dialog_request_clear(r); return FALSE; }
  r->id = id; r->maxlen = maxlen;
  r->purpose = g_strdup(words[2]); r->hints = g_strdup(words[3]);
  return TRUE;
}

guint input_dialog_utf16_length(const char *text)
{
  guint n = 0;
  for (const char *p = text; *p; p = g_utf8_next_char(p)) n += g_utf8_get_char(p) > 0xffff ? 2 : 1;
  return n;
}

char *input_dialog_filter(const char *text, const char *purpose, guint maxlen)
{
  GString *out = g_string_new(NULL);
  guint n = 0;
  gboolean number = !strcmp(purpose, "number") || !strcmp(purpose, "phone");
  gboolean decimal = !strcmp(purpose, "decimal");
  for (const char *p = text; *p; p = g_utf8_next_char(p)) {
    gunichar c = g_utf8_get_char(p);
    guint units = c > 0xffff ? 2 : 1;
    if (number && !(c >= '0' && c <= '9')) continue;
    if (decimal && !(c >= '0' && c <= '9') && c != '.' && c != '-') continue;
    if (maxlen && n + units > maxlen) break;
    g_string_append_unichar(out, c); n += units;
  }
  return g_string_free(out, FALSE);
}

gboolean input_dialog_state_open(InputDialogState *state, gpointer owner, guint64 id)
{
  if (!owner || state->owner) return FALSE;
  state->owner = owner;
  state->id = id;
  return TRUE;
}

gboolean input_dialog_state_cancel(InputDialogState *state, gpointer owner, guint64 id)
{
  if (!owner || state->owner != owner || state->id != id) return FALSE;
  *state = (InputDialogState){0};
  return TRUE;
}

gboolean input_dialog_state_disconnect(InputDialogState *state, gpointer owner)
{
  if (!owner || state->owner != owner) return FALSE;
  *state = (InputDialogState){0};
  return TRUE;
}
