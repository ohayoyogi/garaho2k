// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * ARIB STD-B24 8-unit character strings (as in SI tables: service and event names) to
 * UTF-8. It covers what names use: the Kanji set (JIS X 0208, through iconv's EUC-JP),
 * alphanumerics, hiragana, katakana and JIS X 0201 katakana, with the designations and
 * locking/single shifts that select them. Mosaics, DRCS and the additional symbols are
 * dropped; size and colour controls are skipped.
 */
#include <iconv.h>
#include <stdint.h>
#include <string.h>

#include "arib.h"

enum set { KANJI, ALNUM, HIRAGANA, KATAKANA, JISX0201, DROP1, DROP2 };

/* The 1-byte kana sets: rows 4 and 5 of JIS X 0208 for 0x21-0x76, then these. */
static const char *const kana_tail[2][8] = {
	{ "ゝ", "ゞ", "ー", "。", "「", "」", "、", "・" },
	{ "ヽ", "ヾ", "ー", "。", "「", "」", "、", "・" },
};

static int is_two_byte(enum set s)
{
	return s == KANJI || s == DROP2;
}

static enum set set_for(uint8_t final, int two_byte)
{
	if (two_byte) {
		switch (final) {
		case 0x42: /* Kanji */
		case 0x39: /* JIS compatible Kanji plane 1 */
			return KANJI;
		default: /* plane 2, additional symbols, DRCS */
			return DROP2;
		}
	}
	switch (final) {
	case 0x4a: case 0x36: return ALNUM;
	case 0x30: case 0x37: return HIRAGANA;
	case 0x31: case 0x38: return KATAKANA;
	case 0x49: return JISX0201;
	default: return DROP1;
	}
}

struct out {
	char *p;
	size_t left;
};

static void put(struct out *o, const char *s, size_t n)
{
	if (n >= o->left)
		n = o->left ? o->left - 1 : 0;
	memcpy(o->p, s, n);
	o->p += n;
	o->left -= n;
	*o->p = 0;
}

static void put_jis(struct out *o, iconv_t cd, uint8_t b1, uint8_t b2)
{
	char in[2] = { (char)(b1 | 0x80), (char)(b2 | 0x80) }, buf[8], *ip = in, *op = buf;
	size_t il = 2, ol = sizeof(buf);

	/* Rows 90-94 of the Kanji set are ARIB's additional symbols, not JIS. */
	if (cd == (iconv_t)-1 || b1 >= 0x7a)
		return;
	if (iconv(cd, &ip, &il, &op, &ol) != (size_t)-1)
		put(o, buf, op - buf);
	iconv(cd, NULL, NULL, NULL, NULL);
}

static void put_char(struct out *o, iconv_t cd, enum set s, uint8_t c, uint8_t c2)
{
	char u[4];

	switch (s) {
	case KANJI:
		put_jis(o, cd, c, c2);
		break;
	case ALNUM:
		u[0] = c;
		put(o, u, 1);
		break;
	case HIRAGANA:
	case KATAKANA:
		if (c >= 0x77)
			put(o, kana_tail[s == KATAKANA][c - 0x77], strlen(kana_tail[s == KATAKANA][c - 0x77]));
		else
			put_jis(o, cd, s == HIRAGANA ? 0x24 : 0x25, c);
		break;
	case JISX0201:
		if (c <= 0x5f) {
			unsigned int cp = 0xff61 + (c - 0x21);

			u[0] = 0xe0 | (cp >> 12);
			u[1] = 0x80 | ((cp >> 6) & 0x3f);
			u[2] = 0x80 | (cp & 0x3f);
			put(o, u, 3);
		}
		break;
	default:
		break;
	}
}

size_t arib_to_utf8(const uint8_t *in, size_t len, char *out, size_t outlen)
{
	enum set g[4] = { KANJI, ALNUM, HIRAGANA, KATAKANA };
	int gl = 0, gr = 2;
	struct out o = { out, outlen };
	iconv_t cd = iconv_open("UTF-8", "EUC-JP");
	size_t i = 0;

	if (outlen)
		*out = 0;
	while (i < len) {
		uint8_t c = in[i++];
		int single = -1;

		if (c == 0x0e) { gl = 1; continue; }			/* LS1 */
		if (c == 0x0f) { gl = 0; continue; }			/* LS0 */
		if (c == 0x19 || c == 0x1d) {				/* SS2, SS3 */
			single = c == 0x19 ? 2 : 3;
			if (i >= len)
				break;
			c = in[i++];
		} else if (c == 0x1b) {					/* ESC */
			uint8_t e;

			if (i >= len)
				break;
			e = in[i++];
			switch (e) {
			case 0x6e: gl = 2; continue;			/* LS2 */
			case 0x6f: gl = 3; continue;			/* LS3 */
			case 0x7e: gr = 1; continue;			/* LS1R */
			case 0x7d: gr = 2; continue;			/* LS2R */
			case 0x7c: gr = 3; continue;			/* LS3R */
			case 0x28: case 0x29: case 0x2a: case 0x2b: {	/* 1-byte set to G0-G3 */
				int drcs = 0;

				if (i < len && in[i] == 0x20) {		/* DRCS */
					drcs = 1;
					i++;
				}
				if (i < len) {
					g[e - 0x28] = drcs ? DROP1 : set_for(in[i], 0);
					i++;
				}
				continue;
			}
			case 0x24:					/* 2-byte set */
				if (i < len && in[i] >= 0x28 && in[i] <= 0x2b) {
					int n = in[i++] - 0x28;

					if (i < len && in[i] == 0x20)
						i++, g[n] = DROP2;
					else if (i < len)
						g[n] = set_for(in[i], 1);
					i++;
				} else if (i < len) {
					g[0] = set_for(in[i++], 1);
				}
				continue;
			default:
				continue;
			}
		}
		if (c == 0x20 || c == 0xa0) {
			put(&o, " ", 1);
			continue;
		}
		if (c == 0x0d) {
			put(&o, " ", 1);
			continue;
		}
		if (c < 0x20 || (c >= 0x7f && c <= 0xa0)) {
			/* C0/C1 controls with parameters: skip what names use. */
			if (c == 0x8b || c == 0x90 || c == 0x91 || c == 0x93 || c == 0x94 || c == 0x97)
				i++;			/* SZX, COL, FLC, POL, WMM, HLC */
			continue;
		}
		{
			int high = c >= 0xa1;
			enum set s = g[single >= 0 ? single : high ? gr : gl];
			uint8_t c1 = c & 0x7f, c2 = 0;

			if (is_two_byte(s)) {
				if (i >= len)
					break;
				c2 = in[i++] & 0x7f;
			}
			put_char(&o, cd, s, c1, c2);
		}
	}
	if (cd != (iconv_t)-1)
		iconv_close(cd);
	return outlen ? (size_t)(o.p - out) : 0;
}
