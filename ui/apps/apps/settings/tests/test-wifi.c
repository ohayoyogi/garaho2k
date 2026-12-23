/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/wifi.h"

static void current(void)
{
    WifiReply reply = {0};
    g_assert_true(wifi_parse_current("ok COMPLETED -43 e382ab", &reply));
    g_assert_cmpint(reply.current.signal, ==, -43);
    g_assert_cmpstr(wifi_state_label(reply.state), ==, "接続中");
    g_autofree char *name = wifi_ssid_label(reply.current.ssid);
    g_assert_cmpstr(name, ==, "カ");
    g_assert_true(wifi_parse_current("ok DISCONNECTED -90 -", &reply));
    g_assert_cmpstr(wifi_state_label(reply.state), ==, "切断");
    g_assert_false(wifi_parse_current("ok unknown -90 -", &reply));
    g_assert_false(wifi_parse_current("ok COMPLETED -999 -", &reply));
    g_assert_false(wifi_parse_current("ok COMPLETED -50 F00D", &reply));
}

static void entries(void)
{
    WifiEntry entry;
    g_assert_true(wifi_parse_entry("ok -73 sae e382ab20e382a722", FALSE, &entry));
    g_assert_cmpint(entry.security, ==, WIFI_SAE);
    g_assert_cmpstr(wifi_signal_label(entry.signal), ==, "中");
    g_autofree char *name = wifi_ssid_label(entry.ssid);
    g_assert_cmpstr(name, ==, "カ ェ\"");

    g_assert_true(wifi_parse_entry("ok 42 current ff", TRUE, &entry));
    g_assert_true(entry.current);
    g_assert_cmpint(entry.id, ==, 42);
    g_autofree char *invalid = wifi_ssid_label(entry.ssid);
    g_assert_cmpstr(invalid, ==, "ff");
    g_assert_false(wifi_parse_entry("ok -1 current ff", TRUE, &entry));
    g_assert_false(wifi_parse_entry("ok 42 disabled ff extra", TRUE, &entry));
    g_assert_false(wifi_parse_entry("ok -42 unknown ff", FALSE, &entry));
    g_assert_false(wifi_parse_entry("ok -42 open f", FALSE, &entry));
}

static void mark_saved(void)
{
    g_autofree WifiReply *results = g_new0(WifiReply, 1);
    g_autofree WifiReply *saved = g_new0(WifiReply, 1);
    g_assert_true(wifi_parse_entry("ok -40 psk 41", FALSE, &results->rows[0]));
    g_assert_true(wifi_parse_entry("ok -50 psk 42", FALSE, &results->rows[1]));
    g_assert_true(wifi_parse_entry("ok -60 open 43", FALSE, &results->rows[2]));
    results->count = 3;
    g_assert_true(wifi_parse_entry("ok 4 disabled 42", TRUE, &saved->rows[0]));
    g_assert_true(wifi_parse_entry("ok 7 current 42", TRUE, &saved->rows[1]));
    g_assert_true(wifi_parse_entry("ok 9 - 41", TRUE, &saved->rows[2]));
    saved->count = 3;
    wifi_mark_saved(results, saved);
    g_assert_true(results->rows[0].saved);
    g_assert_cmpint(results->rows[0].id, ==, 9);
    g_assert_false(results->rows[0].current);
    g_assert_true(results->rows[1].saved);
    g_assert_cmpint(results->rows[1].id, ==, 7);
    g_assert_true(results->rows[1].current);
    g_assert_false(results->rows[2].saved);
}

static void passphrase(void)
{
    g_assert_true(wifi_key_valid("example-pass-1234"));
    g_assert_true(wifi_key_valid("example \"\\"));
    g_assert_false(wifi_key_valid("short"));
    g_assert_false(wifi_key_valid("example\npassword"));
    g_assert_false(wifi_key_valid("exampleカ"));
    g_autofree char *maximum = g_strnfill(64, 'a');
    g_assert_false(wifi_key_valid(maximum));
    maximum[63] = '\0';
    g_assert_true(wifi_key_valid(maximum));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/wifi/current", current);
    g_test_add_func("/wifi/entries", entries);
    g_test_add_func("/wifi/mark-saved", mark_saved);
    g_test_add_func("/wifi/passphrase", passphrase);
    return g_test_run();
}
