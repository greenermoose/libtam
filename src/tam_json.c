#include "tam_json.h"
#include "tam_chk.h"
#include "tam_parse.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum {
    ST_ROOT_VALUE = 0,
    ST_ROOT_END,
    ST_OBJ_FIRST,
    ST_OBJ_KEY,
    ST_OBJ_VALUE,
    ST_OBJ_AFTER,
    ST_ARR_FIRST,
    ST_ARR_VALUE,
    ST_ARR_AFTER,
    ST_DONE,
    ST_ERR
};

/* Sentinel cur_type_ value before the first tam_json_next() call. */
#define CUR_NONE (-2)

static inline void stack_set_obj(tam_json_t *j, uint16_t level, bool is_obj) {
    uint64_t bit = UINT64_C(1) << (level & 63u);
    if (is_obj)
        j->stack_[level >> 6] |= bit;
    else
        j->stack_[level >> 6] &= ~bit;
}

static inline bool stack_is_obj(const tam_json_t *j, uint16_t level) {
    return (j->stack_[level >> 6] & (UINT64_C(1) << (level & 63u))) != 0u;
}

static tam_json_type_t fail(tam_json_t *j, size_t offset, const char *reason) {
    j->state_ = ST_ERR;
    j->cur_type_ = (int8_t)TAM_JSON_ERROR;
    j->cur_has_escapes_ = false;
    j->tok_off_ = offset;
    j->tok_len_ = 0u;
    j->err_.line = j->line_;
    j->err_.offset = offset;
    j->err_.reason = reason;
    return TAM_JSON_ERROR;
}

static inline bool is_ws(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static inline bool is_value_delim(const tam_json_t *j, unsigned char c) {
    if (is_ws(c) || c == ',' || c == '}' || c == ']')
        return true;
    if ((j->flags_ & TAM_JSON_COMMENTS) && c == '/')
        return true;
    return false;
}

/* Skip RFC 8259 whitespace and (when TAM_JSON_COMMENTS is enabled) // and
 * block comments. Returns 0 on success, -1 on error (with j->err_ set). */
static int skip_ws(tam_json_t *j) {
    while (j->pos_ < j->len_) {
        unsigned char c = (unsigned char)j->src_[j->pos_];
        if (c == ' ' || c == '\t' || c == '\r') {
            j->pos_++;
            continue;
        }
        if (c == '\n') {
            j->pos_++;
            j->line_++;
            continue;
        }
        if ((j->flags_ & TAM_JSON_COMMENTS) && c == '/') {
            size_t start = j->pos_;
            if (j->pos_ + 1u >= j->len_) {
                fail(j, start, "unexpected '/'");
                return -1;
            }
            unsigned char next = (unsigned char)j->src_[j->pos_ + 1u];
            if (next == '/') {
                j->pos_ += 2u;
                while (j->pos_ < j->len_ && j->src_[j->pos_] != '\n')
                    j->pos_++;
                continue;
            }
            if (next == '*') {
                j->pos_ += 2u;
                bool closed = false;
                while (j->pos_ + 1u < j->len_) {
                    if (j->src_[j->pos_] == '*' && j->src_[j->pos_ + 1u] == '/') {
                        j->pos_ += 2u;
                        closed = true;
                        break;
                    }
                    if (j->src_[j->pos_] == '\n')
                        j->line_++;
                    j->pos_++;
                }
                if (!closed) {
                    if (j->pos_ < j->len_ && j->src_[j->pos_] == '\n')
                        j->line_++;
                    fail(j, start, "unterminated block comment");
                    return -1;
                }
                continue;
            }
            fail(j, start, "unexpected '/'");
            return -1;
        }
        break;
    }
    return 0;
}

static inline int hex_val(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

static bool parse_hex4(const char *p, uint32_t *out) {
    uint32_t v = 0u;
    for (size_t i = 0u; i < 4u; i++) {
        int d = hex_val((unsigned char)p[i]);
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    *out = v;
    return true;
}

static size_t encode_utf8(uint32_t cp, char out[4]) {
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1u;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2u;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3u;
    }
    out[0] = (char)(0xF0u | (cp >> 18));
    out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4u;
}

/* Validate one non-ASCII RFC 3629 UTF-8 sequence starting at j->src_[j->pos_].
 * Returns sequence length (2..4) or 0 if invalid. */
static size_t validate_utf8_seq(const char *s, size_t len, size_t pos) {
    unsigned char b0 = (unsigned char)s[pos];
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (pos + 2u > len) return 0u;
        unsigned char b1 = (unsigned char)s[pos + 1u];
        if ((b1 & 0xC0u) != 0x80u) return 0u;
        return 2u;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (pos + 3u > len) return 0u;
        unsigned char b1 = (unsigned char)s[pos + 1u];
        unsigned char b2 = (unsigned char)s[pos + 2u];
        if ((b2 & 0xC0u) != 0x80u) return 0u;
        if (b0 == 0xE0u) {
            if (b1 < 0xA0u || b1 > 0xBFu) return 0u;
        } else if (b0 == 0xEDu) {
            /* Reject UTF-8 encoded surrogates U+D800..U+DFFF. */
            if (b1 < 0x80u || b1 > 0x9Fu) return 0u;
        } else {
            if ((b1 & 0xC0u) != 0x80u) return 0u;
        }
        return 3u;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (pos + 4u > len) return 0u;
        unsigned char b1 = (unsigned char)s[pos + 1u];
        unsigned char b2 = (unsigned char)s[pos + 2u];
        unsigned char b3 = (unsigned char)s[pos + 3u];
        if ((b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return 0u;
        if (b0 == 0xF0u) {
            if (b1 < 0x90u || b1 > 0xBFu) return 0u;
        } else if (b0 == 0xF4u) {
            /* Reject code points > U+10FFFF. */
            if (b1 < 0x80u || b1 > 0x8Fu) return 0u;
        } else {
            if ((b1 & 0xC0u) != 0x80u) return 0u;
        }
        return 4u;
    }
    return 0u;
}

/* Scan and strictly validate a JSON string starting at the opening '"' at
 * j->pos_. On success, sets j->tok_off_, j->tok_len_, j->cur_has_escapes_,
 * advances j->pos_ past the closing '"', and returns 0. */
static int scan_string(tam_json_t *j) {
    size_t open_pos = j->pos_;
    j->pos_++; /* consume '"' */
    size_t body_start = j->pos_;
    bool has_escapes = false;

    while (j->pos_ < j->len_) {
        unsigned char c = (unsigned char)j->src_[j->pos_];
        if (c == '"') {
            j->tok_off_ = body_start;
            j->tok_len_ = j->pos_ - body_start;
            j->cur_has_escapes_ = has_escapes;
            j->pos_++; /* consume closing '"' */
            return 0;
        }
        if (c < 0x20u) {
            fail(j, j->pos_, "unescaped control character in string");
            return -1;
        }
        if (c == '\\') {
            has_escapes = true;
            size_t esc_pos = j->pos_;
            j->pos_++;
            if (j->pos_ >= j->len_) {
                fail(j, esc_pos, "unterminated escape sequence in string");
                return -1;
            }
            unsigned char e = (unsigned char)j->src_[j->pos_];
            switch (e) {
            case '"':
            case '\\':
            case '/':
            case 'b':
            case 'f':
            case 'n':
            case 'r':
            case 't':
                j->pos_++;
                break;
            case 'u': {
                if (j->pos_ + 5u > j->len_) {
                    fail(j, esc_pos, "truncated \\u escape in string");
                    return -1;
                }
                uint32_t u1 = 0u;
                if (!parse_hex4(j->src_ + j->pos_ + 1u, &u1)) {
                    fail(j, esc_pos, "invalid hex digit in \\u escape");
                    return -1;
                }
                j->pos_ += 5u;
                if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                    fail(j, esc_pos, "unpaired low surrogate in string");
                    return -1;
                }
                if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                    if (j->pos_ + 6u > j->len_ ||
                        j->src_[j->pos_] != '\\' ||
                        j->src_[j->pos_ + 1u] != 'u') {
                        fail(j, esc_pos, "unpaired high surrogate in string");
                        return -1;
                    }
                    uint32_t u2 = 0u;
                    if (!parse_hex4(j->src_ + j->pos_ + 2u, &u2) ||
                        u2 < 0xDC00u || u2 > 0xDFFFu) {
                        fail(j, esc_pos, "invalid low surrogate in string");
                        return -1;
                    }
                    j->pos_ += 6u;
                }
                break;
            }
            default:
                fail(j, esc_pos, "invalid escape sequence in string");
                return -1;
            }
            continue;
        }
        if (c < 0x80u) {
            j->pos_++;
            continue;
        }
        size_t n = validate_utf8_seq(j->src_, j->len_, j->pos_);
        if (n == 0u) {
            fail(j, j->pos_, "invalid UTF-8 in string");
            return -1;
        }
        j->pos_ += n;
    }

    fail(j, open_pos, "unterminated string");
    return -1;
}

static void after_value(tam_json_t *j) {
    if (j->depth_ == 0u) {
        j->state_ = ST_ROOT_END;
    } else if (stack_is_obj(j, (uint16_t)(j->depth_ - 1u))) {
        j->state_ = ST_OBJ_AFTER;
    } else {
        j->state_ = ST_ARR_AFTER;
    }
}

static tam_json_type_t scan_literal(tam_json_t *j, const char *lit, size_t n,
                                    tam_json_type_t type) {
    size_t start = j->pos_;
    if (j->pos_ + n > j->len_ || memcmp(j->src_ + j->pos_, lit, n) != 0)
        return fail(j, start, "invalid literal");
    j->pos_ += n;
    if (j->pos_ < j->len_ && !is_value_delim(j, (unsigned char)j->src_[j->pos_]))
        return fail(j, j->pos_, "unexpected character after literal");
    j->tok_off_ = start;
    j->tok_len_ = n;
    j->cur_has_escapes_ = false;
    j->cur_type_ = (int8_t)type;
    after_value(j);
    return type;
}

static tam_json_type_t scan_number(tam_json_t *j) {
    size_t start = j->pos_;
    if (j->src_[j->pos_] == '-') {
        j->pos_++;
        if (j->pos_ >= j->len_)
            return fail(j, j->pos_, "expected digit after '-'");
    }

    unsigned char c = (unsigned char)j->src_[j->pos_];
    if (c == '0') {
        j->pos_++;
    } else if (c >= '1' && c <= '9') {
        j->pos_++;
        while (j->pos_ < j->len_ &&
               j->src_[j->pos_] >= '0' && j->src_[j->pos_] <= '9') {
            j->pos_++;
        }
    } else {
        return fail(j, j->pos_, "invalid number");
    }

    if (j->pos_ < j->len_ && j->src_[j->pos_] == '.') {
        j->pos_++;
        if (j->pos_ >= j->len_ ||
            j->src_[j->pos_] < '0' || j->src_[j->pos_] > '9') {
            return fail(j, j->pos_, "expected digit after decimal point");
        }
        while (j->pos_ < j->len_ &&
               j->src_[j->pos_] >= '0' && j->src_[j->pos_] <= '9') {
            j->pos_++;
        }
    }

    if (j->pos_ < j->len_ &&
        (j->src_[j->pos_] == 'e' || j->src_[j->pos_] == 'E')) {
        j->pos_++;
        if (j->pos_ < j->len_ &&
            (j->src_[j->pos_] == '+' || j->src_[j->pos_] == '-')) {
            j->pos_++;
        }
        if (j->pos_ >= j->len_ ||
            j->src_[j->pos_] < '0' || j->src_[j->pos_] > '9') {
            return fail(j, j->pos_, "expected digit in exponent");
        }
        while (j->pos_ < j->len_ &&
               j->src_[j->pos_] >= '0' && j->src_[j->pos_] <= '9') {
            j->pos_++;
        }
    }

    if (j->pos_ < j->len_ && !is_value_delim(j, (unsigned char)j->src_[j->pos_]))
        return fail(j, j->pos_, "unexpected character in number");

    j->tok_off_ = start;
    j->tok_len_ = j->pos_ - start;
    j->cur_has_escapes_ = false;
    j->cur_type_ = (int8_t)TAM_JSON_NUMBER;
    after_value(j);
    return TAM_JSON_NUMBER;
}

static tam_json_type_t parse_value(tam_json_t *j) {
    if (j->pos_ >= j->len_)
        return fail(j, j->pos_, "unexpected end of input");

    unsigned char c = (unsigned char)j->src_[j->pos_];
    switch (c) {
    case '{':
        if (j->depth_ >= j->max_depth_)
            return fail(j, j->pos_, "maximum nesting depth exceeded");
        stack_set_obj(j, j->depth_, true);
        j->depth_++;
        j->tok_off_ = j->pos_;
        j->tok_len_ = 1u;
        j->cur_has_escapes_ = false;
        j->pos_++;
        j->state_ = ST_OBJ_FIRST;
        j->cur_type_ = (int8_t)TAM_JSON_OBJECT_START;
        return TAM_JSON_OBJECT_START;

    case '[':
        if (j->depth_ >= j->max_depth_)
            return fail(j, j->pos_, "maximum nesting depth exceeded");
        stack_set_obj(j, j->depth_, false);
        j->depth_++;
        j->tok_off_ = j->pos_;
        j->tok_len_ = 1u;
        j->cur_has_escapes_ = false;
        j->pos_++;
        j->state_ = ST_ARR_FIRST;
        j->cur_type_ = (int8_t)TAM_JSON_ARRAY_START;
        return TAM_JSON_ARRAY_START;

    case '"':
        if (scan_string(j) < 0)
            return TAM_JSON_ERROR;
        j->cur_type_ = (int8_t)TAM_JSON_STRING;
        after_value(j);
        return TAM_JSON_STRING;

    case 't':
        return scan_literal(j, "true", 4u, TAM_JSON_TRUE);
    case 'f':
        return scan_literal(j, "false", 5u, TAM_JSON_FALSE);
    case 'n':
        return scan_literal(j, "null", 4u, TAM_JSON_NULL);

    default:
        if (c == '-' || (c >= '0' && c <= '9'))
            return scan_number(j);
        return fail(j, j->pos_, "unexpected character");
    }
}

int tam_json_init(tam_json_t *j, const char *data, size_t len,
                  const tam_json_opts_t *opts) {
    if (!j) {
        errno = EINVAL;
        return -1;
    }

    memset(j, 0, sizeof(*j));
    j->line_ = 1u;

    unsigned flags = TAM_JSON_STRICT;
    size_t max_depth = TAM_JSON_DEFAULT_DEPTH;
    if (opts) {
        if ((opts->flags & ~TAM_JSON_JSONC) != 0u) {
            fail(j, 0u, "invalid flags");
            errno = EINVAL;
            return -1;
        }
        flags = opts->flags;
        if (opts->max_depth > TAM_JSON_MAX_DEPTH) {
            fail(j, 0u, "max_depth exceeds TAM_JSON_MAX_DEPTH");
            errno = EINVAL;
            return -1;
        }
        if (opts->max_depth > 0u)
            max_depth = opts->max_depth;
    }

    if (len > 0u && !data) {
        fail(j, 0u, "NULL input buffer");
        errno = EINVAL;
        return -1;
    }

    j->src_ = data;
    j->len_ = len;
    j->flags_ = (uint32_t)flags;
    j->max_depth_ = (uint16_t)max_depth;
    j->state_ = ST_ROOT_VALUE;
    j->cur_type_ = CUR_NONE;
    return 0;
}

tam_json_type_t tam_json_next(tam_json_t *j) {
    if (!j) {
        errno = EINVAL;
        return TAM_JSON_ERROR;
    }
    if (j->state_ == ST_ERR)
        return TAM_JSON_ERROR;
    if (j->state_ == ST_DONE)
        return TAM_JSON_END;

    if (skip_ws(j) < 0)
        return TAM_JSON_ERROR;

    switch (j->state_) {
    case ST_ROOT_VALUE:
        return parse_value(j);

    case ST_ROOT_END:
        if (j->pos_ < j->len_)
            return fail(j, j->pos_, "trailing characters after root value");
        j->state_ = ST_DONE;
        j->cur_type_ = (int8_t)TAM_JSON_END;
        j->cur_has_escapes_ = false;
        j->tok_off_ = j->pos_;
        j->tok_len_ = 0u;
        return TAM_JSON_END;

    case ST_OBJ_AFTER:
        if (j->pos_ >= j->len_)
            return fail(j, j->pos_, "unterminated object");
        if (j->src_[j->pos_] == '}') {
            j->tok_off_ = j->pos_;
            j->tok_len_ = 1u;
            j->cur_has_escapes_ = false;
            j->pos_++;
            j->depth_--;
            j->cur_type_ = (int8_t)TAM_JSON_OBJECT_END;
            after_value(j);
            return TAM_JSON_OBJECT_END;
        }
        if (j->src_[j->pos_] != ',')
            return fail(j, j->pos_, "expected ',' or '}' in object");
        j->pos_++;
        j->state_ = ST_OBJ_KEY;
        if (skip_ws(j) < 0)
            return TAM_JSON_ERROR;
        /* fall through to read next key (or trailing '}' in JSONC) */
        if (j->pos_ < j->len_ && j->src_[j->pos_] == '}') {
            if (!(j->flags_ & TAM_JSON_TRAILING_COMMA))
                return fail(j, j->pos_, "trailing comma in object");
            j->tok_off_ = j->pos_;
            j->tok_len_ = 1u;
            j->cur_has_escapes_ = false;
            j->pos_++;
            j->depth_--;
            j->cur_type_ = (int8_t)TAM_JSON_OBJECT_END;
            after_value(j);
            return TAM_JSON_OBJECT_END;
        }
        goto read_obj_key;

    case ST_OBJ_FIRST:
        if (j->pos_ >= j->len_)
            return fail(j, j->pos_, "unterminated object");
        if (j->src_[j->pos_] == '}') {
            j->tok_off_ = j->pos_;
            j->tok_len_ = 1u;
            j->cur_has_escapes_ = false;
            j->pos_++;
            j->depth_--;
            j->cur_type_ = (int8_t)TAM_JSON_OBJECT_END;
            after_value(j);
            return TAM_JSON_OBJECT_END;
        }
        goto read_obj_key;

    case ST_OBJ_KEY:
    read_obj_key:
        if (j->pos_ >= j->len_)
            return fail(j, j->pos_, "unterminated object");
        if (j->src_[j->pos_] != '"')
            return fail(j, j->pos_, "expected string key in object");
        if (scan_string(j) < 0)
            return TAM_JSON_ERROR;
        if (skip_ws(j) < 0)
            return TAM_JSON_ERROR;
        if (j->pos_ >= j->len_ || j->src_[j->pos_] != ':')
            return fail(j, j->pos_, "expected ':' after object key");
        j->pos_++;
        j->state_ = ST_OBJ_VALUE;
        j->cur_type_ = (int8_t)TAM_JSON_KEY;
        return TAM_JSON_KEY;

    case ST_OBJ_VALUE:
        return parse_value(j);

    case ST_ARR_AFTER:
        if (j->pos_ >= j->len_)
            return fail(j, j->pos_, "unterminated array");
        if (j->src_[j->pos_] == ']') {
            j->tok_off_ = j->pos_;
            j->tok_len_ = 1u;
            j->cur_has_escapes_ = false;
            j->pos_++;
            j->depth_--;
            j->cur_type_ = (int8_t)TAM_JSON_ARRAY_END;
            after_value(j);
            return TAM_JSON_ARRAY_END;
        }
        if (j->src_[j->pos_] != ',')
            return fail(j, j->pos_, "expected ',' or ']' in array");
        j->pos_++;
        j->state_ = ST_ARR_VALUE;
        if (skip_ws(j) < 0)
            return TAM_JSON_ERROR;
        if (j->pos_ < j->len_ && j->src_[j->pos_] == ']') {
            if (!(j->flags_ & TAM_JSON_TRAILING_COMMA))
                return fail(j, j->pos_, "trailing comma in array");
            j->tok_off_ = j->pos_;
            j->tok_len_ = 1u;
            j->cur_has_escapes_ = false;
            j->pos_++;
            j->depth_--;
            j->cur_type_ = (int8_t)TAM_JSON_ARRAY_END;
            after_value(j);
            return TAM_JSON_ARRAY_END;
        }
        return parse_value(j);

    case ST_ARR_FIRST:
        if (j->pos_ >= j->len_)
            return fail(j, j->pos_, "unterminated array");
        if (j->src_[j->pos_] == ']') {
            j->tok_off_ = j->pos_;
            j->tok_len_ = 1u;
            j->cur_has_escapes_ = false;
            j->pos_++;
            j->depth_--;
            j->cur_type_ = (int8_t)TAM_JSON_ARRAY_END;
            after_value(j);
            return TAM_JSON_ARRAY_END;
        }
        return parse_value(j);

    case ST_ARR_VALUE:
        return parse_value(j);

    default:
        return fail(j, j->pos_, "invalid parser state");
    }
}

int tam_json_skip(tam_json_t *j) {
    if (!j) {
        errno = EINVAL;
        return -1;
    }
    if (j->state_ == ST_ERR) {
        errno = EILSEQ;
        return -1;
    }

    tam_json_type_t ev;
    if (j->cur_type_ == CUR_NONE || j->cur_type_ == (int8_t)TAM_JSON_KEY) {
        ev = tam_json_next(j);
        if (ev == TAM_JSON_ERROR) {
            errno = EILSEQ;
            return -1;
        }
        if (ev != TAM_JSON_OBJECT_START && ev != TAM_JSON_ARRAY_START)
            return 0;
    } else if (j->cur_type_ == (int8_t)TAM_JSON_OBJECT_START ||
               j->cur_type_ == (int8_t)TAM_JSON_ARRAY_START) {
        ev = (tam_json_type_t)j->cur_type_;
    } else if (j->cur_type_ == (int8_t)TAM_JSON_STRING ||
               j->cur_type_ == (int8_t)TAM_JSON_NUMBER ||
               j->cur_type_ == (int8_t)TAM_JSON_TRUE ||
               j->cur_type_ == (int8_t)TAM_JSON_FALSE ||
               j->cur_type_ == (int8_t)TAM_JSON_NULL) {
        return 0;
    } else {
        errno = EINVAL;
        return -1;
    }

    uint16_t target_depth = (uint16_t)(j->depth_ - 1u);
    (void)ev;
    for (;;) {
        ev = tam_json_next(j);
        if (ev == TAM_JSON_ERROR || ev == TAM_JSON_END) {
            errno = EILSEQ;
            return -1;
        }
        if ((ev == TAM_JSON_OBJECT_END || ev == TAM_JSON_ARRAY_END) &&
            j->depth_ == target_depth) {
            return 0;
        }
    }
}

size_t tam_json_depth(const tam_json_t *j) {
    return j ? (size_t)j->depth_ : 0u;
}

tam_json_error_t tam_json_error(const tam_json_t *j) {
    if (!j) {
        tam_json_error_t empty = { 0u, 0u, NULL };
        return empty;
    }
    return j->err_;
}

tam_sv_t tam_json_raw(const tam_json_t *j) {
    if (!j) return TAM_SV_EMPTY;
    switch (j->cur_type_) {
    case TAM_JSON_KEY:
    case TAM_JSON_STRING:
    case TAM_JSON_NUMBER:
    case TAM_JSON_TRUE:
    case TAM_JSON_FALSE:
    case TAM_JSON_NULL:
        return tam_sv_from_parts(j->src_ + j->tok_off_, j->tok_len_);
    default:
        return TAM_SV_EMPTY;
    }
}

bool tam_json_has_escapes(const tam_json_t *j) {
    if (!j) return false;
    if (j->cur_type_ != (int8_t)TAM_JSON_KEY &&
        j->cur_type_ != (int8_t)TAM_JSON_STRING) {
        return false;
    }
    return j->cur_has_escapes_;
}

static bool is_string_event(const tam_json_t *j) {
    return j && (j->cur_type_ == (int8_t)TAM_JSON_KEY ||
                 j->cur_type_ == (int8_t)TAM_JSON_STRING);
}

/* Decode one escape sequence starting at s[i] == '\\' (already validated by
 * scan_string). Advances *i past the escape and writes 1..4 UTF-8 bytes into
 * unit. Returns the number of bytes written. */
static size_t decode_escape(const char *s, size_t *i, char unit[4]) {
    (*i)++; /* skip '\\' */
    char e = s[(*i)++];
    switch (e) {
    case '"':  unit[0] = '"';  return 1u;
    case '\\': unit[0] = '\\'; return 1u;
    case '/':  unit[0] = '/';  return 1u;
    case 'b':  unit[0] = '\b'; return 1u;
    case 'f':  unit[0] = '\f'; return 1u;
    case 'n':  unit[0] = '\n'; return 1u;
    case 'r':  unit[0] = '\r'; return 1u;
    case 't':  unit[0] = '\t'; return 1u;
    case 'u': {
        uint32_t cp = 0u;
        (void)parse_hex4(s + *i, &cp);
        *i += 4u;
        if (cp >= 0xD800u && cp <= 0xDBFFu) {
            uint32_t lo = 0u;
            (void)parse_hex4(s + *i + 2u, &lo);
            *i += 6u;
            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
        }
        return encode_utf8(cp, unit);
    }
    default:
        unit[0] = e;
        return 1u;
    }
}

/* Decode validated raw string body `(s, len)` into `buf` (capacity `cap`,
 * leaving room for NUL). When `buf == NULL`, only measures the decoded length.
 * Sets `*out_len` to the full decoded byte length. Returns true if all bytes
 * + NUL fit in `buf` (or `buf == NULL`), false if truncated. */
static bool decode_string(const char *s, size_t len, char *buf, size_t cap,
                          size_t *out_len) {
    size_t i = 0u;
    size_t out = 0u;
    bool overflow = false;

    while (i < len) {
        if (s[i] == '\\') {
            char unit[4];
            size_t n = decode_escape(s, &i, unit);
            if (buf) {
                if (!overflow && cap > 0u && out + n < cap)
                    memcpy(buf + out, unit, n);
                else
                    overflow = true;
            }
            out += n;
        } else {
            size_t run_start = i;
            while (i < len && s[i] != '\\')
                i++;
            size_t n = i - run_start;
            if (buf) {
                if (!overflow && cap > 0u && out + n < cap)
                    memcpy(buf + out, s + run_start, n);
                else
                    overflow = true;
            }
            out += n;
        }
    }

    *out_len = out;
    if (buf) {
        if (overflow || cap == 0u) {
            if (cap > 0u) buf[0] = '\0';
            return false;
        }
        buf[out] = '\0';
    }
    return true;
}

int tam_json_string_buf(const tam_json_t *j, char *buf, size_t cap,
                        size_t *out_len) {
    if (!is_string_event(j) || (!buf && cap > 0u)) {
        errno = EINVAL;
        return -1;
    }

    const char *raw = j->src_ + j->tok_off_;
    size_t raw_len = j->tok_len_;

    if (!j->cur_has_escapes_) {
        if (out_len) *out_len = raw_len;
        if (!buf) return 0;
        if (cap == 0u || raw_len >= cap) {
            if (cap > 0u) buf[0] = '\0';
            errno = ENOBUFS;
            return -1;
        }
        if (raw_len > 0u) memcpy(buf, raw, raw_len);
        buf[raw_len] = '\0';
        return 0;
    }

    size_t decoded = 0u;
    bool ok = decode_string(raw, raw_len, buf, cap, &decoded);
    if (out_len) *out_len = decoded;
    if (!ok) {
        errno = ENOBUFS;
        return -1;
    }
    return 0;
}

int tam_json_string_arena(const tam_json_t *j, tam_arena_t *arena,
                          tam_sv_t *out) {
    if (!is_string_event(j) || !arena || !out) {
        errno = EINVAL;
        return -1;
    }

    size_t decoded = 0u;
    if (tam_json_string_buf(j, NULL, 0u, &decoded) < 0)
        return -1;

    size_t alloc_sz = 0u;
    if (tam_add_overflow(decoded, 1u, &alloc_sz)) {
        errno = ENOMEM;
        return -1;
    }

    char *p = tam_arena_alloc(arena, alloc_sz);
    if (!p)
        return -1;

    if (tam_json_string_buf(j, p, alloc_sz, &decoded) < 0)
        return -1;

    out->ptr = p;
    out->len = decoded;
    return 0;
}

char *tam_json_string_dup(const tam_json_t *j, size_t *out_len) {
    if (!is_string_event(j)) {
        errno = EINVAL;
        return NULL;
    }

    size_t decoded = 0u;
    if (tam_json_string_buf(j, NULL, 0u, &decoded) < 0)
        return NULL;

    size_t alloc_sz = 0u;
    if (tam_add_overflow(decoded, 1u, &alloc_sz)) {
        errno = ENOMEM;
        return NULL;
    }

    char *p = malloc(alloc_sz);
    if (!p) {
        errno = ENOMEM;
        return NULL;
    }

    if (tam_json_string_buf(j, p, alloc_sz, &decoded) < 0) {
        free(p);
        return NULL;
    }

    if (out_len) *out_len = decoded;
    return p;
}

bool tam_json_string_eq(const tam_json_t *j, tam_sv_t expected) {
    if (!is_string_event(j))
        return false;
    if (expected.len > 0u && !expected.ptr)
        return false;

    const char *raw = j->src_ + j->tok_off_;
    size_t raw_len = j->tok_len_;

    if (!j->cur_has_escapes_) {
        if (raw_len != expected.len) return false;
        return raw_len == 0u || memcmp(raw, expected.ptr, raw_len) == 0;
    }

    size_t i = 0u;
    size_t matched = 0u;
    while (i < raw_len) {
        if (raw[i] == '\\') {
            char unit[4];
            size_t n = decode_escape(raw, &i, unit);
            if (matched + n > expected.len ||
                memcmp(expected.ptr + matched, unit, n) != 0) {
                return false;
            }
            matched += n;
        } else {
            size_t run_start = i;
            while (i < raw_len && raw[i] != '\\')
                i++;
            size_t n = i - run_start;
            if (matched + n > expected.len ||
                memcmp(expected.ptr + matched, raw + run_start, n) != 0) {
                return false;
            }
            matched += n;
        }
    }
    return matched == expected.len;
}

bool tam_json_string_eq_cstr(const tam_json_t *j, const char *expected) {
    if (!expected) return false;
    return tam_json_string_eq(j, tam_sv_from_cstr(expected));
}

int tam_json_i64(const tam_json_t *j, int64_t *out) {
    if (!j || !out || j->cur_type_ != (int8_t)TAM_JSON_NUMBER) {
        errno = EINVAL;
        return -1;
    }
    return tam_parse_sv_i64(tam_json_raw(j), 10, TAM_PARSE_NONE, out);
}

int tam_json_u64(const tam_json_t *j, uint64_t *out) {
    if (!j || !out || j->cur_type_ != (int8_t)TAM_JSON_NUMBER) {
        errno = EINVAL;
        return -1;
    }
    return tam_parse_sv_u64(tam_json_raw(j), 10, TAM_PARSE_NONE, out);
}

int tam_json_f64(const tam_json_t *j, double *out) {
    if (!j || !out || j->cur_type_ != (int8_t)TAM_JSON_NUMBER) {
        errno = EINVAL;
        return -1;
    }
    return tam_parse_sv_f64(tam_json_raw(j), TAM_PARSE_NONE, out);
}
