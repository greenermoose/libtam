/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Keysym name lookup, formatting, case folding, and Unicode conversion.
 * Zero heap allocations; no libxkbcommon dependency. */
#include "tam_keymap_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sym_entry {
	tam_keysym_t sym;
	const char *name;
};

/* Canonical X11/XKB keysym names. */
static const struct sym_entry sym_table[] = {
	/* ASCII punctuation & space */
	{ 0x0020u, "space" },
	{ 0x0021u, "exclam" },
	{ 0x0022u, "quotedbl" },
	{ 0x0023u, "numbersign" },
	{ 0x0024u, "dollar" },
	{ 0x0025u, "percent" },
	{ 0x0026u, "ampersand" },
	{ 0x0027u, "apostrophe" },
	{ 0x0028u, "parenleft" },
	{ 0x0029u, "parenright" },
	{ 0x002au, "asterisk" },
	{ 0x002bu, "plus" },
	{ 0x002cu, "comma" },
	{ 0x002du, "minus" },
	{ 0x002eu, "period" },
	{ 0x002fu, "slash" },
	{ 0x003au, "colon" },
	{ 0x003bu, "semicolon" },
	{ 0x003cu, "less" },
	{ 0x003du, "equal" },
	{ 0x003eu, "greater" },
	{ 0x003fu, "question" },
	{ 0x0040u, "at" },
	{ 0x005bu, "bracketleft" },
	{ 0x005cu, "backslash" },
	{ 0x005du, "bracketright" },
	{ 0x005eu, "asciicircum" },
	{ 0x005fu, "underscore" },
	{ 0x0060u, "grave" },
	{ 0x007bu, "braceleft" },
	{ 0x007cu, "bar" },
	{ 0x007du, "braceright" },
	{ 0x007eu, "asciitilde" },

	/* Latin-1 & European symbols used in layouts */
	{ 0x00a0u, "nobreakspace" },
	{ 0x00a1u, "exclamdown" },
	{ 0x00a2u, "cent" },
	{ 0x00a3u, "sterling" },
	{ 0x00a4u, "currency" },
	{ 0x00a5u, "yen" },
	{ 0x00a6u, "brokenbar" },
	{ 0x00a7u, "section" },
	{ 0x00a8u, "diaeresis" },
	{ 0x00a9u, "copyright" },
	{ 0x00aau, "ordfeminine" },
	{ 0x00abu, "guillemotleft" },
	{ 0x00acu, "notsign" },
	{ 0x00aeu, "registered" },
	{ 0x00b0u, "degree" },
	{ 0x00b1u, "plusminus" },
	{ 0x00b2u, "twosuperior" },
	{ 0x00b3u, "threesuperior" },
	{ 0x00b4u, "acute" },
	{ 0x00b5u, "mu" },
	{ 0x00b6u, "paragraph" },
	{ 0x00b7u, "periodcentered" },
	{ 0x00b8u, "cedilla" },
	{ 0x00b9u, "onesuperior" },
	{ 0x00bau, "masculine" },
	{ 0x00bbu, "guillemotright" },
	{ 0x00bcu, "onequarter" },
	{ 0x00bdu, "onehalf" },
	{ 0x00beu, "threequarters" },
	{ 0x00bfu, "questiondown" },
	{ 0x00c0u, "Agrave" },
	{ 0x00c1u, "Aacute" },
	{ 0x00c2u, "Acircumflex" },
	{ 0x00c3u, "Atilde" },
	{ 0x00c4u, "Adiaeresis" },
	{ 0x00c5u, "Aring" },
	{ 0x00c6u, "AE" },
	{ 0x00c7u, "Ccedilla" },
	{ 0x00c8u, "Egrave" },
	{ 0x00c9u, "Eacute" },
	{ 0x00cau, "Ecircumflex" },
	{ 0x00cbu, "Ediaeresis" },
	{ 0x00ccu, "Igrave" },
	{ 0x00cdu, "Iacute" },
	{ 0x00ceu, "Icircumflex" },
	{ 0x00cfu, "Idiaeresis" },
	{ 0x00d0u, "ETH" },
	{ 0x00d1u, "Ntilde" },
	{ 0x00d2u, "Ograve" },
	{ 0x00d3u, "Oacute" },
	{ 0x00d4u, "Ocircumflex" },
	{ 0x00d5u, "Otilde" },
	{ 0x00d6u, "Odiaeresis" },
	{ 0x00d7u, "multiply" },
	{ 0x00d8u, "Oslash" },
	{ 0x00d9u, "Ugrave" },
	{ 0x00dau, "Uacute" },
	{ 0x00dbu, "Ucircumflex" },
	{ 0x00dcu, "Udiaeresis" },
	{ 0x00ddu, "Yacute" },
	{ 0x00deu, "THORN" },
	{ 0x00dfu, "ssharp" },
	{ 0x00e0u, "agrave" },
	{ 0x00e1u, "aacute" },
	{ 0x00e2u, "acircumflex" },
	{ 0x00e3u, "atilde" },
	{ 0x00e4u, "adiaeresis" },
	{ 0x00e5u, "aring" },
	{ 0x00e6u, "ae" },
	{ 0x00e7u, "ccedilla" },
	{ 0x00e8u, "egrave" },
	{ 0x00e9u, "eacute" },
	{ 0x00eau, "ecircumflex" },
	{ 0x00ebu, "ediaeresis" },
	{ 0x00ecu, "igrave" },
	{ 0x00edu, "iacute" },
	{ 0x00eeu, "icircumflex" },
	{ 0x00efu, "idiaeresis" },
	{ 0x00f0u, "eth" },
	{ 0x00f1u, "ntilde" },
	{ 0x00f2u, "ograve" },
	{ 0x00f3u, "oacute" },
	{ 0x00f4u, "ocircumflex" },
	{ 0x00f5u, "otilde" },
	{ 0x00f6u, "odiaeresis" },
	{ 0x00f7u, "division" },
	{ 0x00f8u, "oslash" },
	{ 0x00f9u, "ugrave" },
	{ 0x00fau, "uacute" },
	{ 0x00fbu, "ucircumflex" },
	{ 0x00fcu, "udiaeresis" },
	{ 0x00fdu, "yacute" },
	{ 0x00feu, "thorn" },
	{ 0x00ffu, "ydiaeresis" },

	/* Typographic & currency */
	{ 0x0aa9u, "emdash" },
	{ 0x0aaau, "endash" },
	{ 0x0aaeu, "ellipsis" },
	{ 0x0ad0u, "leftsinglequotemark" },
	{ 0x0ad1u, "rightsinglequotemark" },
	{ 0x13bcu, "OE" },
	{ 0x13bdu, "oe" },
	{ 0x20acu, "EuroSign" },

	/* ISO & Dead keys */
	{ TAM_KEYSYM_ISO_Level3_Shift, "ISO_Level3_Shift" },
	{ TAM_KEYSYM_ISO_Next_Group,   "ISO_Next_Group" },
	{ TAM_KEYSYM_ISO_Left_Tab,     "ISO_Left_Tab" },
	{ TAM_KEYSYM_dead_grave,       "dead_grave" },
	{ TAM_KEYSYM_dead_acute,       "dead_acute" },
	{ TAM_KEYSYM_dead_circumflex,  "dead_circumflex" },
	{ TAM_KEYSYM_dead_tilde,       "dead_tilde" },
	{ TAM_KEYSYM_dead_diaeresis,   "dead_diaeresis" },
	{ TAM_KEYSYM_dead_abovering,   "dead_abovering" },
	{ TAM_KEYSYM_dead_cedilla,     "dead_cedilla" },

	/* Navigation, editing, system */
	{ TAM_KEYSYM_BackSpace,        "BackSpace" },
	{ TAM_KEYSYM_Tab,              "Tab" },
	{ TAM_KEYSYM_Return,           "Return" },
	{ TAM_KEYSYM_Pause,            "Pause" },
	{ TAM_KEYSYM_Scroll_Lock,      "Scroll_Lock" },
	{ TAM_KEYSYM_Escape,           "Escape" },
	{ TAM_KEYSYM_Multi_key,        "Multi_key" },
	{ TAM_KEYSYM_Home,             "Home" },
	{ TAM_KEYSYM_Left,             "Left" },
	{ TAM_KEYSYM_Up,               "Up" },
	{ TAM_KEYSYM_Right,            "Right" },
	{ TAM_KEYSYM_Down,             "Down" },
	{ TAM_KEYSYM_Prior,            "Prior" },
	{ TAM_KEYSYM_Next,             "Next" },
	{ TAM_KEYSYM_End,              "End" },
	{ TAM_KEYSYM_Print,            "Print" },
	{ TAM_KEYSYM_Insert,           "Insert" },
	{ TAM_KEYSYM_Menu,             "Menu" },
	{ TAM_KEYSYM_Num_Lock,         "Num_Lock" },
	{ TAM_KEYSYM_Delete,           "Delete" },

	/* Keypad */
	{ TAM_KEYSYM_KP_Enter,         "KP_Enter" },
	{ TAM_KEYSYM_KP_Home,          "KP_Home" },
	{ TAM_KEYSYM_KP_Left,          "KP_Left" },
	{ TAM_KEYSYM_KP_Up,            "KP_Up" },
	{ TAM_KEYSYM_KP_Right,         "KP_Right" },
	{ TAM_KEYSYM_KP_Down,          "KP_Down" },
	{ TAM_KEYSYM_KP_Prior,         "KP_Prior" },
	{ TAM_KEYSYM_KP_Next,          "KP_Next" },
	{ TAM_KEYSYM_KP_End,           "KP_End" },
	{ TAM_KEYSYM_KP_Begin,         "KP_Begin" },
	{ TAM_KEYSYM_KP_Insert,        "KP_Insert" },
	{ TAM_KEYSYM_KP_Delete,        "KP_Delete" },
	{ TAM_KEYSYM_KP_Multiply,      "KP_Multiply" },
	{ TAM_KEYSYM_KP_Add,           "KP_Add" },
	{ TAM_KEYSYM_KP_Subtract,      "KP_Subtract" },
	{ TAM_KEYSYM_KP_Decimal,       "KP_Decimal" },
	{ TAM_KEYSYM_KP_Divide,        "KP_Divide" },
	{ TAM_KEYSYM_KP_0,             "KP_0" },
	{ TAM_KEYSYM_KP_1,             "KP_1" },
	{ TAM_KEYSYM_KP_2,             "KP_2" },
	{ TAM_KEYSYM_KP_3,             "KP_3" },
	{ TAM_KEYSYM_KP_4,             "KP_4" },
	{ TAM_KEYSYM_KP_5,             "KP_5" },
	{ TAM_KEYSYM_KP_6,             "KP_6" },
	{ TAM_KEYSYM_KP_7,             "KP_7" },
	{ TAM_KEYSYM_KP_8,             "KP_8" },
	{ TAM_KEYSYM_KP_9,             "KP_9" },

	/* Function keys F1..F24 */
	{ 0xffbeu, "F1" },  { 0xffbfu, "F2" },  { 0xffc0u, "F3" },  { 0xffc1u, "F4" },
	{ 0xffc2u, "F5" },  { 0xffc3u, "F6" },  { 0xffc4u, "F7" },  { 0xffc5u, "F8" },
	{ 0xffc6u, "F9" },  { 0xffc7u, "F10" }, { 0xffc8u, "F11" }, { 0xffc9u, "F12" },
	{ 0xffcau, "F13" }, { 0xffcbu, "F14" }, { 0xffccu, "F15" }, { 0xffcdu, "F16" },
	{ 0xffceu, "F17" }, { 0xffcfu, "F18" }, { 0xffd0u, "F19" }, { 0xffd1u, "F20" },
	{ 0xffd2u, "F21" }, { 0xffd3u, "F22" }, { 0xffd4u, "F23" }, { 0xffd5u, "F24" },

	/* Modifiers */
	{ TAM_KEYSYM_Shift_L,          "Shift_L" },
	{ TAM_KEYSYM_Shift_R,          "Shift_R" },
	{ TAM_KEYSYM_Control_L,        "Control_L" },
	{ TAM_KEYSYM_Control_R,        "Control_R" },
	{ TAM_KEYSYM_Caps_Lock,        "Caps_Lock" },
	{ TAM_KEYSYM_Shift_Lock,       "Shift_Lock" },
	{ TAM_KEYSYM_Meta_L,           "Meta_L" },
	{ TAM_KEYSYM_Meta_R,           "Meta_R" },
	{ TAM_KEYSYM_Alt_L,            "Alt_L" },
	{ TAM_KEYSYM_Alt_R,            "Alt_R" },
	{ TAM_KEYSYM_Super_L,          "Super_L" },
	{ TAM_KEYSYM_Super_R,          "Super_R" },
	{ TAM_KEYSYM_Hyper_L,          "Hyper_L" },
	{ TAM_KEYSYM_Hyper_R,          "Hyper_R" },

	/* VT switching */
	{ 0x1008fe01u, "XF86Switch_VT_1" },
	{ 0x1008fe02u, "XF86Switch_VT_2" },
	{ 0x1008fe03u, "XF86Switch_VT_3" },
	{ 0x1008fe04u, "XF86Switch_VT_4" },
	{ 0x1008fe05u, "XF86Switch_VT_5" },
	{ 0x1008fe06u, "XF86Switch_VT_6" },
	{ 0x1008fe07u, "XF86Switch_VT_7" },
	{ 0x1008fe08u, "XF86Switch_VT_8" },
	{ 0x1008fe09u, "XF86Switch_VT_9" },
	{ 0x1008fe0au, "XF86Switch_VT_10" },
	{ 0x1008fe0bu, "XF86Switch_VT_11" },
	{ 0x1008fe0cu, "XF86Switch_VT_12" },

	/* Media, brightness, power, touchpad */
	{ TAM_KEYSYM_XF86MonBrightnessUp,    "XF86MonBrightnessUp" },
	{ TAM_KEYSYM_XF86MonBrightnessDown,  "XF86MonBrightnessDown" },
	{ TAM_KEYSYM_XF86KbdLightOnOff,      "XF86KbdLightOnOff" },
	{ TAM_KEYSYM_XF86KbdBrightnessUp,    "XF86KbdBrightnessUp" },
	{ TAM_KEYSYM_XF86KbdBrightnessDown,  "XF86KbdBrightnessDown" },
	{ TAM_KEYSYM_XF86AudioLowerVolume,   "XF86AudioLowerVolume" },
	{ TAM_KEYSYM_XF86AudioMute,          "XF86AudioMute" },
	{ TAM_KEYSYM_XF86AudioRaiseVolume,   "XF86AudioRaiseVolume" },
	{ TAM_KEYSYM_XF86AudioPlay,          "XF86AudioPlay" },
	{ TAM_KEYSYM_XF86AudioStop,          "XF86AudioStop" },
	{ TAM_KEYSYM_XF86AudioPrev,          "XF86AudioPrev" },
	{ TAM_KEYSYM_XF86AudioNext,          "XF86AudioNext" },
	{ TAM_KEYSYM_XF86Calculator,         "XF86Calculator" },
	{ TAM_KEYSYM_XF86PowerOff,           "XF86PowerOff" },
	{ TAM_KEYSYM_XF86Eject,              "XF86Eject" },
	{ TAM_KEYSYM_XF86AudioPause,         "XF86AudioPause" },
	{ TAM_KEYSYM_XF86TouchpadToggle,     "XF86TouchpadToggle" },
	{ TAM_KEYSYM_XF86TouchpadOn,         "XF86TouchpadOn" },
	{ TAM_KEYSYM_XF86TouchpadOff,        "XF86TouchpadOff" },
	{ TAM_KEYSYM_XF86AudioMicMute,       "XF86AudioMicMute" },
};

/* Common XKB aliases (not returned by to_name, accepted by from_name). */
static const struct sym_entry sym_aliases[] = {
	{ TAM_KEYSYM_Prior, "Page_Up" },
	{ TAM_KEYSYM_Next,  "Page_Down" },
	{ TAM_KEYSYM_KP_Prior, "KP_Page_Up" },
	{ TAM_KEYSYM_KP_Next,  "KP_Page_Down" },
	{ TAM_KEYSYM_dead_abovering, "dead_ring" },
	{ 0x0027u, "quoteright" },
	{ 0x0060u, "quoteleft" },
};

static bool str_eq(const char *a, const char *b, bool ci)
{
	if (!ci)
		return strcmp(a, b) == 0;
	while (*a != '\0' && *b != '\0') {
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return false;
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

tam_keysym_t tam_km_entry_to_sym(uint32_t entry)
{
	if (entry == 0u)
		return TAM_KEYSYM_NO_SYMBOL;
	if ((entry & TAM_KBD_DEAD_BIT) != 0u) {
		switch (entry & ~TAM_KBD_DEAD_BIT) {
		case TAM_KBD_DEAD_ACUTE:      return TAM_KEYSYM_dead_acute;
		case TAM_KBD_DEAD_GRAVE:      return TAM_KEYSYM_dead_grave;
		case TAM_KBD_DEAD_CIRCUMFLEX: return TAM_KEYSYM_dead_circumflex;
		case TAM_KBD_DEAD_TILDE:      return TAM_KEYSYM_dead_tilde;
		case TAM_KBD_DEAD_DIAERESIS:  return TAM_KEYSYM_dead_diaeresis;
		case TAM_KBD_DEAD_CEDILLA:    return TAM_KEYSYM_dead_cedilla;
		case TAM_KBD_DEAD_RING:       return TAM_KEYSYM_dead_abovering;
		default:                     return TAM_KEYSYM_NO_SYMBOL;
		}
	}
	if ((entry >= 0x0020u && entry <= 0x007eu) ||
	    (entry >= 0x00a0u && entry <= 0x00ffu))
		return entry;
	switch (entry) {
	case 0x0152u: return 0x13bcu; /* OE */
	case 0x0153u: return 0x13bdu; /* oe */
	case 0x2013u: return 0x0aaau; /* endash */
	case 0x2014u: return 0x0aa9u; /* emdash */
	case 0x2018u: return 0x0ad0u; /* leftsinglequotemark */
	case 0x2019u: return 0x0ad1u; /* rightsinglequotemark */
	case 0x2026u: return 0x0aaeu; /* ellipsis */
	case 0x20acu: return 0x20acu; /* EuroSign */
	default:
		if (entry >= 0x0100u && entry <= 0x10ffffu)
			return 0x01000000u | entry;
		return TAM_KEYSYM_NO_SYMBOL;
	}
}

bool tam_km_is_caps_pair(tam_keysym_t lo, tam_keysym_t hi)
{
	if (lo >= 'a' && lo <= 'z' && hi == lo - 32u)
		return true;
	if (((lo >= 0x00e0u && lo <= 0x00f6u) ||
	     (lo >= 0x00f8u && lo <= 0x00feu)) &&
	    hi == lo - 0x20u)
		return true;
	if (lo == 0x13bdu && hi == 0x13bcu) /* oe / OE */
		return true;
	return false;
}

tam_keysym_t tam_keysym_from_name(const char *name, bool case_insensitive)
{
	if (name == NULL || name[0] == '\0')
		return TAM_KEYSYM_NO_SYMBOL;

	/* Single ASCII letter or digit */
	if (name[1] == '\0') {
		unsigned char c = (unsigned char)name[0];
		if ((c >= '0' && c <= '9') ||
		    (c >= 'A' && c <= 'Z') ||
		    (c >= 'a' && c <= 'z'))
			return (tam_keysym_t)c;
	}

	if (str_eq(name, "NoSymbol", case_insensitive))
		return TAM_KEYSYM_NO_SYMBOL;

	/* Search canonical table first */
	for (size_t i = 0; i < sizeof(sym_table) / sizeof(sym_table[0]); i++) {
		if (str_eq(name, sym_table[i].name, case_insensitive))
			return sym_table[i].sym;
	}
	/* Search aliases */
	for (size_t i = 0; i < sizeof(sym_aliases) / sizeof(sym_aliases[0]); i++) {
		if (str_eq(name, sym_aliases[i].name, case_insensitive))
			return sym_aliases[i].sym;
	}

	/* Unicode keysym syntax: UXXXX (4..6 hex digits) */
	if ((name[0] == 'U' || (case_insensitive && name[0] == 'u')) &&
	    name[1] != '\0') {
		char *end = NULL;
		unsigned long cp = strtoul(name + 1, &end, 16);
		if (*end == '\0' && cp > 0ul && cp <= 0x10fffful) {
			if ((cp >= 0x20ul && cp <= 0x7eul) ||
			    (cp >= 0xa0ul && cp <= 0xfful))
				return (tam_keysym_t)cp;
			return 0x01000000u | (tam_keysym_t)cp;
		}
	}

	/* Hex keysym syntax: 0x... */
	if (name[0] == '0' && (name[1] == 'x' || name[1] == 'X') &&
	    name[2] != '\0') {
		char *end = NULL;
		unsigned long v = strtoul(name + 2, &end, 16);
		if (*end == '\0' && v <= 0x1ffffffful)
			return (tam_keysym_t)v;
	}

	return TAM_KEYSYM_NO_SYMBOL;
}

int tam_keysym_to_name(tam_keysym_t sym, char *buf, size_t buf_size)
{
	if (buf == NULL || buf_size == 0)
		return -1;
	if (sym == TAM_KEYSYM_NO_SYMBOL) {
		int n = snprintf(buf, buf_size, "NoSymbol");
		return (n >= 0 && (size_t)n < buf_size) ? n : -1;
	}
	if ((sym >= '0' && sym <= '9') ||
	    (sym >= 'A' && sym <= 'Z') ||
	    (sym >= 'a' && sym <= 'z')) {
		if (buf_size < 2) {
			buf[0] = '\0';
			return -1;
		}
		buf[0] = (char)sym;
		buf[1] = '\0';
		return 1;
	}
	for (size_t i = 0; i < sizeof(sym_table) / sizeof(sym_table[0]); i++) {
		if (sym_table[i].sym == sym) {
			int n = snprintf(buf, buf_size, "%s", sym_table[i].name);
			return (n >= 0 && (size_t)n < buf_size) ? n : -1;
		}
	}
	if ((sym & 0xff000000u) == 0x01000000u) {
		uint32_t cp = sym & 0x00ffffffu;
		if (cp <= 0x10ffffu) {
			int n = snprintf(buf, buf_size, "U%04X", cp);
			return (n >= 0 && (size_t)n < buf_size) ? n : -1;
		}
	}
	buf[0] = '\0';
	return -1;
}

tam_keysym_t tam_keysym_to_lower(tam_keysym_t sym)
{
	if (sym >= 'A' && sym <= 'Z')
		return sym + 32u;
	if ((sym >= 0x00c0u && sym <= 0x00d6u) ||
	    (sym >= 0x00d8u && sym <= 0x00deu))
		return sym + 0x20u;
	if (sym == 0x13bcu)
		return 0x13bdu; /* OE -> oe */
	return sym;
}

tam_keysym_t tam_keysym_to_upper(tam_keysym_t sym)
{
	if (sym >= 'a' && sym <= 'z')
		return sym - 32u;
	if ((sym >= 0x00e0u && sym <= 0x00f6u) ||
	    (sym >= 0x00f8u && sym <= 0x00feu))
		return sym - 0x20u;
	if (sym == 0x13bdu)
		return 0x13bcu; /* oe -> OE */
	return sym;
}

uint32_t tam_keysym_to_utf32(tam_keysym_t sym)
{
	if ((sym >= 0x0020u && sym <= 0x007eu) ||
	    (sym >= 0x00a0u && sym <= 0x00ffu))
		return sym;
	if ((sym & 0xff000000u) == 0x01000000u) {
		uint32_t cp = sym & 0x00ffffffu;
		return cp <= 0x10ffffu ? cp : 0u;
	}
	switch (sym) {
	case 0x13bcu: return 0x0152u;
	case 0x13bdu: return 0x0153u;
	case 0x0aa9u: return 0x2014u;
	case 0x0aaau: return 0x2013u;
	case 0x0aaeu: return 0x2026u;
	case 0x0ad0u: return 0x2018u;
	case 0x0ad1u: return 0x2019u;
	case 0x20acu: return 0x20acu;
	case TAM_KEYSYM_BackSpace: return 0x0008u;
	case TAM_KEYSYM_Tab:       return 0x0009u;
	case TAM_KEYSYM_Return:    return 0x000du;
	case TAM_KEYSYM_Escape:    return 0x001bu;
	case TAM_KEYSYM_Delete:    return 0x007fu;
	default: return 0u;
	}
}
