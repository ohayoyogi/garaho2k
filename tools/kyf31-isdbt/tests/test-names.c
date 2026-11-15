// SPDX-License-Identifier: GPL-2.0-or-later
/* The ARIB decoder on known strings, and the SDT parser on a TS file if one is given. */
#include <stdio.h>
#include <string.h>

#include "../arib.h"
#include "../sdt.h"

static int check(const char *what, const uint8_t *in, size_t len, const char *want)
{
	char out[128];

	arib_to_utf8(in, len, out, sizeof(out));
	if (strcmp(out, want)) {
		printf("FAIL %s: \"%s\", want \"%s\"\n", what, out, want);
		return 1;
	}
	printf("ok %s: %s\n", what, out);
	return 0;
}

int main(int argc, char **argv)
{
	/* LS1R (alphanumerics in GR), kanji in GL: a typical 1seg service name. */
	static const uint8_t name[] = { 0x1b, 0x7e, 0xce, 0xc8, 0xcb, 0x37, 0x48, 0x42, 0x53,
		0xc7, 0x21, 0x26, 0x45, 0x6c, 0x35, 0x7e };
	/* The default GR (hiragana), then katakana by SS3, then LS1 alphanumerics. */
	static const uint8_t kana[] = { 0xa2, 0xa4, 0x1d, 0x2b, 0x0e, 0x41, 0x42 };
	int fail = 0;

	fail |= check("1seg name", name, sizeof(name), "NHK携帯G・東京");
	fail |= check("kana", kana, sizeof(kana), "あいカAB");
	if (argc > 1) {
		FILE *f = fopen(argv[1], "rb");
		uint8_t p[188];
		struct sdt s;

		sdt_init(&s);
		while (f && fread(p, 1, 188, f) == 188 && !s.done)
			sdt_feed(&s, p);
		if (f)
			fclose(f);
		printf("%s: service 0x%x type 0x%x \"%s\"\n", argv[1], s.service_id, s.service_type,
		       s.done ? s.name : "(none)");
		fail |= !s.done;
	}
	return fail;
}
