/**
 * @file codepage.c
 * @desc Code page conversion and East Asian / legacy encoding detection for
 *       SSH-Chatter. Supports UTF-8, single-byte DOS/Windows code pages
 *       (CP437, CP850, CP852, CP1251), and East Asian multi-byte encodings
 *       (CP949, EUC-KR, JOHAB, CP932, EUC-JP, CP936, GB18030, CP950/Big5).
 */

#include "ssh_chatter/codepage.h"
#include "ssh_chatter/host.h"
#include <errno.h>
#include <iconv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef SSH_CHATTER_HAVE_UCHARDET
#include <uchardet.h>
#endif

/* Encode a single Unicode codepoint as UTF-8. */
static size_t session_encode_utf8_codepoint(uint32_t codepoint, char *output,
                                            size_t capacity)
{
    if (output == nullptr || capacity == 0U) {
        return 0U;
    }

    if (codepoint <= 0x7FU) {
        output[0] = (char)codepoint;
        return 1U;
    }

    if (codepoint <= 0x7FFU) {
        if (capacity < 2U) {
            return 0U;
        }
        output[0] = (char)(0xC0U | ((codepoint >> 6U) & 0x1FU));
        output[1] = (char)(0x80U | (codepoint & 0x3FU));
        return 2U;
    }

    if (codepoint <= 0xFFFFU) {
        if (capacity < 3U) {
            return 0U;
        }
        output[0] = (char)(0xE0U | ((codepoint >> 12U) & 0x0FU));
        output[1] = (char)(0x80U | ((codepoint >> 6U) & 0x3FU));
        output[2] = (char)(0x80U | (codepoint & 0x3FU));
        return 3U;
    }

    if (codepoint <= 0x10FFFFU) {
        if (capacity < 4U) {
            return 0U;
        }
        output[0] = (char)(0xF0U | ((codepoint >> 18U) & 0x07U));
        output[1] = (char)(0x80U | ((codepoint >> 12U) & 0x3FU));
        output[2] = (char)(0x80U | ((codepoint >> 6U) & 0x3FU));
        output[3] = (char)(0x80U | (codepoint & 0x3FU));
        return 4U;
    }

    output[0] = '?';
    return 1U;
}

/* Return byte length of one UTF-8 sequence starting at data[0] (1..4 if valid
 * RFC 3629 UTF-8 within remaining, else 1 to advance past a single bad byte). */
static size_t session_utf8_sequence_len(const unsigned char *data,
                                        size_t remaining)
{
    if (data == nullptr || remaining == 0U) {
        return 0U;
    }

    const unsigned char lead = data[0];
    if (lead < 0x80U) {
        return 1U;
    }
    if (lead >= 0xC2U && lead <= 0xDFU) {
        if (remaining >= 2U && data[1] >= 0x80U && data[1] <= 0xBFU) {
            return 2U;
        }
        return 1U;
    }
    if (lead >= 0xE0U && lead <= 0xEFU) {
        const unsigned char lo = (lead == 0xE0U) ? 0xA0U : 0x80U;
        const unsigned char hi = (lead == 0xEDU) ? 0x9FU : 0xBFU;
        if (remaining >= 3U && data[1] >= lo && data[1] <= hi &&
            data[2] >= 0x80U && data[2] <= 0xBFU) {
            return 3U;
        }
        return 1U;
    }
    if (lead >= 0xF0U && lead <= 0xF4U) {
        const unsigned char lo = (lead == 0xF0U) ? 0x90U : 0x80U;
        const unsigned char hi = (lead == 0xF4U) ? 0x8FU : 0xBFU;
        if (remaining >= 4U && data[1] >= lo && data[1] <= hi &&
            data[2] >= 0x80U && data[2] <= 0xBFU && data[3] >= 0x80U &&
            data[3] <= 0xBFU) {
            return 4U;
        }
        return 1U;
    }
    return 1U;
}

/* CP437 - IBM PC (English/Western) */
static const uint16_t kCp437ToUnicode[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA,
    0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6,
    0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC,
    0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192, 0x00E1, 0x00ED, 0x00F3, 0x00FA,
    0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC,
    0x00A1, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561,
    0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B,
    0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567, 0x2568,
    0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518,
    0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x03B1, 0x00DF, 0x0393,
    0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4,
    0x221E, 0x03C6, 0x03B5, 0x2229, 0x2261, 0x00B1, 0x2265, 0x2264, 0x2320,
    0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2,
    0x25A0, 0x00A0,
};

/* CP850 - Western European (DOS Latin 1) */
static const uint16_t kCp850ToUnicode[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA,
    0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6,
    0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC,
    0x00F8, 0x00A3, 0x00D8, 0x00D7, 0x0192, 0x00E1, 0x00ED, 0x00F3, 0x00FA,
    0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x00AE, 0x00AC, 0x00BD, 0x00BC,
    0x00A1, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1,
    0x00C2, 0x00C0, 0x00A9, 0x2563, 0x2551, 0x2557, 0x255D, 0x00A2, 0x00A5,
    0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x00E3, 0x00C3,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4, 0x00F0,
    0x00D0, 0x00CA, 0x00CB, 0x00C8, 0x0131, 0x00CD, 0x00CE, 0x00CF, 0x2518,
    0x250C, 0x2588, 0x2584, 0x00A6, 0x00CC, 0x2580, 0x00D3, 0x00DF, 0x00D4,
    0x00D2, 0x00F5, 0x00D5, 0x00B5, 0x00FE, 0x00DE, 0x00DA, 0x00DB, 0x00D9,
    0x00FD, 0x00DD, 0x00AF, 0x00B4, 0x00AD, 0x00B1, 0x2017, 0x00BE, 0x00B6,
    0x00A7, 0x00F7, 0x00B8, 0x00B0, 0x00A8, 0x00B7, 0x00B9, 0x00B3, 0x00B2,
    0x25A0, 0x00A0,
};

/* CP852 - Central European (DOS Latin 2) - Polish, Czech, etc. */
static const uint16_t kCp852ToUnicode[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x016F, 0x0107, 0x00E7, 0x0142,
    0x00EB, 0x0150, 0x0151, 0x00EE, 0x0179, 0x00C4, 0x0106, 0x00C9, 0x0139,
    0x013A, 0x00F4, 0x00F6, 0x013D, 0x013E, 0x015A, 0x015B, 0x00D6, 0x00DC,
    0x0164, 0x0165, 0x0141, 0x00D7, 0x010D, 0x00E1, 0x00ED, 0x00F3, 0x00FA,
    0x0104, 0x0105, 0x017D, 0x017E, 0x0118, 0x0119, 0x00AC, 0x017A, 0x010C,
    0x015F, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1,
    0x00C2, 0x011A, 0x015E, 0x2563, 0x2551, 0x2557, 0x255D, 0x017B, 0x017C,
    0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x0102, 0x0103,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4, 0x0111,
    0x0110, 0x010E, 0x00CB, 0x010F, 0x0147, 0x00CD, 0x00CE, 0x011B, 0x2518,
    0x250C, 0x2588, 0x2584, 0x0162, 0x016E, 0x2580, 0x00D3, 0x00DF, 0x00D4,
    0x0143, 0x0144, 0x0148, 0x0160, 0x0161, 0x0154, 0x00DA, 0x0155, 0x0170,
    0x00FD, 0x00DD, 0x0163, 0x00B4, 0x00AD, 0x02DD, 0x02DB, 0x02C7, 0x02D8,
    0x00A7, 0x00F7, 0x00B8, 0x00B0, 0x00A8, 0x02D9, 0x0171, 0x0158, 0x0159,
    0x25A0, 0x00A0,
};

/* CP1251 - Cyrillic (Russian) */
static const uint16_t kCp1251ToUnicode[128] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC,
    0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F, 0x0452, 0x2018,
    0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0459,
    0x203A, 0x045A, 0x045C, 0x045B, 0x045F, 0x00A0, 0x040E, 0x045E, 0x0408,
    0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC,
    0x00AD, 0x00AE, 0x0407, 0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5,
    0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455,
    0x0457, 0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
    0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F, 0x0420,
    0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427, 0x0428, 0x0429,
    0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F, 0x0430, 0x0431, 0x0432,
    0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043A, 0x043B,
    0x043C, 0x043D, 0x043E, 0x043F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0444,
    0x0445, 0x0446, 0x0447, 0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D,
    0x044E, 0x044F,
};

static const uint16_t *session_single_byte_table(session_codepage_t codepage)
{
    switch (codepage) {
    case SESSION_CODEPAGE_CP437:
        return kCp437ToUnicode;
    case SESSION_CODEPAGE_CP850:
        return kCp850ToUnicode;
    case SESSION_CODEPAGE_CP852:
        return kCp852ToUnicode;
    case SESSION_CODEPAGE_CP1251:
        return kCp1251ToUnicode;
    default:
        return nullptr;
    }
}

bool session_codepage_is_east_asian(session_codepage_t codepage)
{
    switch (codepage) {
    case SESSION_CODEPAGE_CP949:
    case SESSION_CODEPAGE_EUC_KR:
    case SESSION_CODEPAGE_JOHAB:
    case SESSION_CODEPAGE_CP932:
    case SESSION_CODEPAGE_EUC_JP:
    case SESSION_CODEPAGE_CP936:
    case SESSION_CODEPAGE_GB18030:
    case SESSION_CODEPAGE_CP950:
        return true;
    default:
        return false;
    }
}

/* Return ordered iconv candidate names (without //TRANSLIT) for a code page. */
static const char *const *session_codepage_iconv_candidates(
    session_codepage_t codepage, size_t *count_out)
{
    static const char *const kCp437[] = {"CP437", "IBM437"};
    static const char *const kCp850[] = {"CP850", "IBM850"};
    static const char *const kCp852[] = {"CP852", "IBM852"};
    static const char *const kCp1251[] = {"CP1251", "WINDOWS-1251"};
    static const char *const kCp949[] = {"CP949", "UHC", "MSCP949", "MS949",
                                         "EUC-KR"};
    static const char *const kEucKr[] = {"EUC-KR", "EUCKR", "KS_C_5601-1987",
                                         "CP949"};
    static const char *const kJohab[] = {"JOHAB", "CP1361"};
    static const char *const kCp932[] = {"CP932", "SJIS-WIN", "WINDOWS-31J",
                                         "SHIFT_JIS", "SJIS"};
    static const char *const kEucJp[] = {"EUC-JP", "EUC-JP-MS", "EUCJP"};
    static const char *const kCp936[] = {"CP936", "GBK", "GB18030", "GB2312"};
    static const char *const kGb18030[] = {"GB18030", "GBK", "CP936"};
    static const char *const kCp950[] = {"CP950", "BIG5-HKSCS", "BIG5",
                                         "CN-BIG5"};

    switch (codepage) {
    case SESSION_CODEPAGE_CP437:
        *count_out = sizeof(kCp437) / sizeof(kCp437[0]);
        return kCp437;
    case SESSION_CODEPAGE_CP850:
        *count_out = sizeof(kCp850) / sizeof(kCp850[0]);
        return kCp850;
    case SESSION_CODEPAGE_CP852:
        *count_out = sizeof(kCp852) / sizeof(kCp852[0]);
        return kCp852;
    case SESSION_CODEPAGE_CP1251:
        *count_out = sizeof(kCp1251) / sizeof(kCp1251[0]);
        return kCp1251;
    case SESSION_CODEPAGE_CP949:
        *count_out = sizeof(kCp949) / sizeof(kCp949[0]);
        return kCp949;
    case SESSION_CODEPAGE_EUC_KR:
        *count_out = sizeof(kEucKr) / sizeof(kEucKr[0]);
        return kEucKr;
    case SESSION_CODEPAGE_JOHAB:
        *count_out = sizeof(kJohab) / sizeof(kJohab[0]);
        return kJohab;
    case SESSION_CODEPAGE_CP932:
        *count_out = sizeof(kCp932) / sizeof(kCp932[0]);
        return kCp932;
    case SESSION_CODEPAGE_EUC_JP:
        *count_out = sizeof(kEucJp) / sizeof(kEucJp[0]);
        return kEucJp;
    case SESSION_CODEPAGE_CP936:
        *count_out = sizeof(kCp936) / sizeof(kCp936[0]);
        return kCp936;
    case SESSION_CODEPAGE_GB18030:
        *count_out = sizeof(kGb18030) / sizeof(kGb18030[0]);
        return kGb18030;
    case SESSION_CODEPAGE_CP950:
        *count_out = sizeof(kCp950) / sizeof(kCp950[0]);
        return kCp950;
    default:
        *count_out = 0U;
        return nullptr;
    }
}

/* Open an iconv descriptor converting between `codepage` and UTF-8.
 * Never attaches //TRANSLIT to the source charset; for UTF-8 -> codepage,
 * tries <name>//TRANSLIT first and falls back to plain <name> across aliases. */
static iconv_t session_codepage_iconv_open(session_codepage_t codepage,
                                           bool to_utf8)
{
    size_t count = 0U;
    const char *const *candidates =
        session_codepage_iconv_candidates(codepage, &count);
    if (candidates == nullptr || count == 0U) {
        return (iconv_t)(-1);
    }

    if (to_utf8) {
        for (size_t idx = 0U; idx < count; ++idx) {
            iconv_t cd = iconv_open("UTF-8", candidates[idx]);
            if (cd != (iconv_t)(-1)) {
                return cd;
            }
        }
        return (iconv_t)(-1);
    }

    /* UTF-8 -> codepage: prefer //TRANSLIT when supported, then plain. */
    for (size_t idx = 0U; idx < count; ++idx) {
        char with_translit[64];
        int written = snprintf(with_translit, sizeof(with_translit),
                               "%s//TRANSLIT", candidates[idx]);
        if (written > 0 && (size_t)written < sizeof(with_translit)) {
            iconv_t cd = iconv_open(with_translit, "UTF-8");
            if (cd != (iconv_t)(-1)) {
                return cd;
            }
        }
    }
    for (size_t idx = 0U; idx < count; ++idx) {
        iconv_t cd = iconv_open(candidates[idx], "UTF-8");
        if (cd != (iconv_t)(-1)) {
            return cd;
        }
    }
    return (iconv_t)(-1);
}

/* Strictly decode one exact byte sequence (1..4 bytes) to UTF-8.
 * Returns 0 if the sequence is invalid or incomplete in `codepage`. */
static size_t session_codepage_iconv_strict(session_codepage_t codepage,
                                            const unsigned char *bytes,
                                            size_t length, char *output,
                                            size_t capacity)
{
    if (bytes == nullptr || length == 0U || output == nullptr ||
        capacity == 0U) {
        return 0U;
    }

    iconv_t cd = session_codepage_iconv_open(codepage, true);
    if (cd == (iconv_t)(-1)) {
        return 0U;
    }

    char utf8_buffer[16];
    char *in_ptr = (char *)bytes;
    size_t in_left = length;
    char *out_ptr = utf8_buffer;
    size_t out_left = sizeof(utf8_buffer);

    size_t rc = iconv(cd, &in_ptr, &in_left, &out_ptr, &out_left);
    iconv_close(cd);

    if (rc == (size_t)-1 || in_left != 0U) {
        return 0U;
    }

    const size_t produced = sizeof(utf8_buffer) - out_left;
    if (produced == 0U) {
        return 0U;
    }
    if (produced > capacity) {
        /* Never split a UTF-8 sequence across a tiny caller buffer. */
        output[0] = '?';
        return 1U;
    }

    memcpy(output, utf8_buffer, produced);
    return produced;
}

static void session_codepage_context_reset(session_codepage_context_t *context)
{
    if (context != nullptr) {
        context->lead_byte = 0U;
        context->state = 0;
        memset(context->pending, 0, sizeof(context->pending));
    }
}

static bool session_codepage_is_lead_byte(session_codepage_t codepage,
                                          unsigned char byte)
{
    switch (codepage) {
    case SESSION_CODEPAGE_CP932:
        return (byte >= 0x81U && byte <= 0x9FU) ||
               (byte >= 0xE0U && byte <= 0xFCU);
    case SESSION_CODEPAGE_EUC_KR:
        return byte >= 0xA1U && byte <= 0xFEU;
    case SESSION_CODEPAGE_EUC_JP:
        return byte == 0x8EU || byte == 0x8FU ||
               (byte >= 0xA1U && byte <= 0xFEU);
    case SESSION_CODEPAGE_JOHAB:
        return (byte >= 0x84U && byte <= 0xD3U) ||
               (byte >= 0xD8U && byte <= 0xDEU) ||
               (byte >= 0xE0U && byte <= 0xF9U);
    case SESSION_CODEPAGE_CP949:
    case SESSION_CODEPAGE_CP936:
    case SESSION_CODEPAGE_GB18030:
    case SESSION_CODEPAGE_CP950:
        return byte >= 0x81U && byte <= 0xFEU;
    default:
        return false;
    }
}

/* Stateful MBCS (1/2/3/4-byte) conversion for East Asian encodings.
 * Lossless recovery: whenever a pending sequence fails validation, '?' is
 * emitted for the failed lead byte and all subsequent bytes are reprocessed
 * from state 0, so a trail byte that is itself a valid ASCII or lead byte
 * is never dropped. */
static size_t session_codepage_mbcs_to_utf8(session_codepage_t codepage,
                                            session_codepage_context_t *context,
                                            unsigned char byte, char *output,
                                            size_t capacity)
{
    if (context == nullptr || output == nullptr || capacity == 0U) {
        return 0U;
    }

    if (context->state == 0) {
        if (byte < 0x80U) {
            output[0] = (char)byte;
            return 1U;
        }
        if (session_codepage_is_lead_byte(codepage, byte)) {
            context->pending[0] = byte;
            context->lead_byte = byte;
            context->state = 1;
            return 0U;
        }

        /* Only CP932 half-width katakana (0xA1..0xDF) and CP936 Euro (0x80)
         * are legitimate single high bytes; reject C1 control pass-through
         * (0x80..0x9F) that glibc EUC-KR/EUC-JP/CP950 otherwise emit as U+008x. */
        const bool allowed_single_high =
            (codepage == SESSION_CODEPAGE_CP932 && byte >= 0xA1U &&
             byte <= 0xDFU) ||
            (codepage == SESSION_CODEPAGE_CP936 && byte == 0x80U);
        if (!allowed_single_high) {
            output[0] = '?';
            return 1U;
        }
        unsigned char single[1] = {byte};
        size_t produced = session_codepage_iconv_strict(codepage, single, 1U,
                                                        output, capacity);
        if (produced == 0U) {
            output[0] = '?';
            return 1U;
        }
        return produced;
    }

    if (context->state == 1) {
        const unsigned char b0 = context->pending[0];

        /* EUC-JP SS3 (0x8F + 0xA1..0xFE + 0xA1..0xFE) takes 3 bytes. */
        if (codepage == SESSION_CODEPAGE_EUC_JP && b0 == 0x8FU) {
            if (byte >= 0xA1U && byte <= 0xFEU) {
                context->pending[1] = byte;
                context->state = 2;
                return 0U;
            }
            session_codepage_context_reset(context);
            output[0] = '?';
            size_t rest = session_codepage_mbcs_to_utf8(
                codepage, context, byte, output + 1U, capacity - 1U);
            return 1U + rest;
        }

        /* GB18030 4-byte sequence (0x81..0xFE, 0x30..0x39, 0x81..0xFE, 0x30..0x39).
         * Also accepted under CP936 so streaming AUTO sessions that start with
         * shared 2-byte GBK characters (e.g. 中) can still decode later 4-byte
         * GB18030 characters while preserving CP936's single-byte 0x80 Euro. */
        if ((codepage == SESSION_CODEPAGE_GB18030 ||
             codepage == SESSION_CODEPAGE_CP936) &&
            byte >= 0x30U && byte <= 0x39U) {
            context->pending[1] = byte;
            context->state = 2;
            return 0U;
        }

        /* Standard 2-byte pair. */
        unsigned char pair[2] = {b0, byte};
        session_codepage_context_reset(context);
        size_t used = session_codepage_iconv_strict(codepage, pair, 2U, output,
                                                    capacity);
        if (used > 0U) {
            return used;
        }

        output[0] = '?';
        size_t rest = session_codepage_mbcs_to_utf8(
            codepage, context, byte, output + 1U, capacity - 1U);
        return 1U + rest;
    }

    if (context->state == 2) {
        const unsigned char b0 = context->pending[0];
        const unsigned char b1 = context->pending[1];

        if (codepage == SESSION_CODEPAGE_EUC_JP && b0 == 0x8FU) {
            unsigned char triple[3] = {b0, b1, byte};
            session_codepage_context_reset(context);
            size_t used = session_codepage_iconv_strict(codepage, triple, 3U,
                                                        output, capacity);
            if (used > 0U) {
                return used;
            }
            size_t written = 0U;
            output[written++] = '?';
            written += session_codepage_mbcs_to_utf8(
                codepage, context, b1, output + written, capacity - written);
            written += session_codepage_mbcs_to_utf8(
                codepage, context, byte, output + written, capacity - written);
            return written;
        }

        if (codepage == SESSION_CODEPAGE_GB18030 ||
            codepage == SESSION_CODEPAGE_CP936) {
            if (byte >= 0x81U && byte <= 0xFEU) {
                context->pending[2] = byte;
                context->state = 3;
                return 0U;
            }
            session_codepage_context_reset(context);
            size_t written = 0U;
            output[written++] = '?';
            written += session_codepage_mbcs_to_utf8(
                codepage, context, b1, output + written, capacity - written);
            written += session_codepage_mbcs_to_utf8(
                codepage, context, byte, output + written, capacity - written);
            return written;
        }
    }

    if (context->state == 3 &&
        (codepage == SESSION_CODEPAGE_GB18030 ||
         codepage == SESSION_CODEPAGE_CP936)) {
        const unsigned char b0 = context->pending[0];
        const unsigned char b1 = context->pending[1];
        const unsigned char b2 = context->pending[2];
        unsigned char quad[4] = {b0, b1, b2, byte};
        session_codepage_context_reset(context);
        size_t used = session_codepage_iconv_strict(SESSION_CODEPAGE_GB18030,
                                                    quad, 4U, output, capacity);
        if (used > 0U) {
            return used;
        }
        size_t written = 0U;
        output[written++] = '?';
        written += session_codepage_mbcs_to_utf8(
            codepage, context, b1, output + written, capacity - written);
        written += session_codepage_mbcs_to_utf8(
            codepage, context, b2, output + written, capacity - written);
        written += session_codepage_mbcs_to_utf8(
            codepage, context, byte, output + written, capacity - written);
        return written;
    }

    /* Unexpected state: reset cleanly and reprocess byte. */
    session_codepage_context_reset(context);
    return session_codepage_mbcs_to_utf8(codepage, context, byte, output,
                                         capacity);
}

size_t session_codepage_byte_to_utf8(session_codepage_t codepage,
                                     session_codepage_context_t *context,
                                     unsigned char byte, char *output,
                                     size_t capacity)
{
    if (output == nullptr || capacity == 0U || context == nullptr) {
        return 0U;
    }

    /* Multi-byte East Asian codepages go through the stateful MBCS decoder
     * BEFORE any ASCII fast-path, because ASCII bytes (e.g., 0x41..0x7A in
     * CP949/Big5/Shift-JIS/GBK or 0x30..0x39 in GB18030) are valid trail
     * bytes when a lead byte is pending. */
    if (session_codepage_is_east_asian(codepage)) {
        return session_codepage_mbcs_to_utf8(codepage, context, byte, output,
                                             capacity);
    }

    /* ASCII passthrough for single-byte tables, UTF-8, and default paths. */
    if (byte < 0x80U) {
        session_codepage_context_reset(context);
        output[0] = (char)byte;
        return 1U;
    }

    session_codepage_context_reset(context);

    const uint16_t *table = session_single_byte_table(codepage);
    if (table != nullptr) {
        const uint32_t codepoint = table[byte - 0x80U];
        size_t produced =
            session_encode_utf8_codepoint(codepoint, output, capacity);
        if (produced == 0U) {
            output[0] = '?';
            return 1U;
        }
        return produced;
    }

    if (codepage == SESSION_CODEPAGE_UTF8) {
        output[0] = (char)byte;
        return 1U;
    }

    size_t produced = session_encode_utf8_codepoint(0xFFFD, output, capacity);
    if (produced == 0U) {
        output[0] = '?';
        return 1U;
    }
    return produced;
}

session_codepage_t session_codepage_for_language(int language)
{
    switch (language) {
    case SESSION_UI_LANGUAGE_KO:
        return SESSION_CODEPAGE_CP949;
    case SESSION_UI_LANGUAGE_JP:
        return SESSION_CODEPAGE_CP932;
    case SESSION_UI_LANGUAGE_ZH:
        return SESSION_CODEPAGE_CP936;
    case SESSION_UI_LANGUAGE_RU:
        return SESSION_CODEPAGE_CP1251;
    case SESSION_UI_LANGUAGE_DE:
    case SESSION_UI_LANGUAGE_FR:
        return SESSION_CODEPAGE_CP850;
    case SESSION_UI_LANGUAGE_PL:
        return SESSION_CODEPAGE_CP852;
    case SESSION_UI_LANGUAGE_EN:
    default:
        return SESSION_CODEPAGE_CP437;
    }
}

int session_codepage_language(session_codepage_t codepage)
{
    switch (codepage) {
    case SESSION_CODEPAGE_CP949:
    case SESSION_CODEPAGE_EUC_KR:
    case SESSION_CODEPAGE_JOHAB:
        return SESSION_UI_LANGUAGE_KO;
    case SESSION_CODEPAGE_CP932:
    case SESSION_CODEPAGE_EUC_JP:
        return SESSION_UI_LANGUAGE_JP;
    case SESSION_CODEPAGE_CP936:
    case SESSION_CODEPAGE_GB18030:
    case SESSION_CODEPAGE_CP950:
        return SESSION_UI_LANGUAGE_ZH;
    case SESSION_CODEPAGE_CP1251:
        return SESSION_UI_LANGUAGE_RU;
    case SESSION_CODEPAGE_CP852:
        return SESSION_UI_LANGUAGE_PL;
    case SESSION_CODEPAGE_CP437:
        return SESSION_UI_LANGUAGE_EN;
    default:
        return SESSION_UI_LANGUAGE_COUNT;
    }
}

uint8_t session_codepage_room_id(session_codepage_t codepage)
{
    switch (codepage) {
    case SESSION_CODEPAGE_UTF8:
        return CHAT_ROOM_UTF8;
    case SESSION_CODEPAGE_CP437:
        return CHAT_ROOM_MAIN;
    case SESSION_CODEPAGE_CP949:
    case SESSION_CODEPAGE_EUC_KR:
    case SESSION_CODEPAGE_JOHAB:
        return (uint8_t)SESSION_CODEPAGE_CP949 + 1U;
    case SESSION_CODEPAGE_CP932:
    case SESSION_CODEPAGE_EUC_JP:
        return (uint8_t)SESSION_CODEPAGE_CP932 + 1U;
    case SESSION_CODEPAGE_CP936:
    case SESSION_CODEPAGE_GB18030:
    case SESSION_CODEPAGE_CP950:
        return (uint8_t)SESSION_CODEPAGE_CP936 + 1U;
    case SESSION_CODEPAGE_CP1251:
    case SESSION_CODEPAGE_CP850:
    case SESSION_CODEPAGE_CP852:
        return (uint8_t)codepage + 1U;
    default:
        return CHAT_ROOM_MAIN;
    }
}

bool session_codepage_from_name(const char *name, session_codepage_t *out)
{
    if (name == nullptr || name[0] == '\0' || out == nullptr) {
        return false;
    }

    static const struct {
        const char *alias;
        session_codepage_t codepage;
    } kAliases[] = {
        {"utf-8", SESSION_CODEPAGE_UTF8},
        {"utf8", SESSION_CODEPAGE_UTF8},
        {"cp437", SESSION_CODEPAGE_CP437},
        {"ibm437", SESSION_CODEPAGE_CP437},
        {"cp949", SESSION_CODEPAGE_CP949},
        {"uhc", SESSION_CODEPAGE_CP949},
        {"ms949", SESSION_CODEPAGE_CP949},
        {"mscp949", SESSION_CODEPAGE_CP949},
        {"windows-949", SESSION_CODEPAGE_CP949},
        {"euc-kr", SESSION_CODEPAGE_EUC_KR},
        {"euckr", SESSION_CODEPAGE_EUC_KR},
        {"ks_c_5601", SESSION_CODEPAGE_EUC_KR},
        {"ks_c_5601-1987", SESSION_CODEPAGE_EUC_KR},
        {"ksc5601", SESSION_CODEPAGE_EUC_KR},
        {"ksx1001", SESSION_CODEPAGE_EUC_KR},
        {"johab", SESSION_CODEPAGE_JOHAB},
        {"cp1361", SESSION_CODEPAGE_JOHAB},
        {"cp932", SESSION_CODEPAGE_CP932},
        {"sjis", SESSION_CODEPAGE_CP932},
        {"shift_jis", SESSION_CODEPAGE_CP932},
        {"shift-jis", SESSION_CODEPAGE_CP932},
        {"sjis-win", SESSION_CODEPAGE_CP932},
        {"windows-31j", SESSION_CODEPAGE_CP932},
        {"ms932", SESSION_CODEPAGE_CP932},
        {"euc-jp", SESSION_CODEPAGE_EUC_JP},
        {"eucjp", SESSION_CODEPAGE_EUC_JP},
        {"euc-jp-ms", SESSION_CODEPAGE_EUC_JP},
        {"cp936", SESSION_CODEPAGE_CP936},
        {"gbk", SESSION_CODEPAGE_CP936},
        {"gb2312", SESSION_CODEPAGE_CP936},
        {"ms936", SESSION_CODEPAGE_CP936},
        {"gb18030", SESSION_CODEPAGE_GB18030},
        {"cp950", SESSION_CODEPAGE_CP950},
        {"big5", SESSION_CODEPAGE_CP950},
        {"big-5", SESSION_CODEPAGE_CP950},
        {"cn-big5", SESSION_CODEPAGE_CP950},
        {"ms950", SESSION_CODEPAGE_CP950},
        {"cp1251", SESSION_CODEPAGE_CP1251},
        {"windows-1251", SESSION_CODEPAGE_CP1251},
        {"win1251", SESSION_CODEPAGE_CP1251},
        {"cp850", SESSION_CODEPAGE_CP850},
        {"ibm850", SESSION_CODEPAGE_CP850},
        {"cp852", SESSION_CODEPAGE_CP852},
        {"ibm852", SESSION_CODEPAGE_CP852},
        {"auto", SESSION_CODEPAGE_AUTO},
    };

    for (size_t idx = 0U; idx < sizeof(kAliases) / sizeof(kAliases[0]); ++idx) {
        if (strcasecmp(name, kAliases[idx].alias) == 0) {
            *out = kAliases[idx].codepage;
            return true;
        }
    }
    return false;
}

const char *session_codepage_name(session_codepage_t codepage)
{
    switch (codepage) {
    case SESSION_CODEPAGE_UTF8:
        return "UTF-8";
    case SESSION_CODEPAGE_CP437:
        return "CP437";
    case SESSION_CODEPAGE_CP949:
        return "CP949";
    case SESSION_CODEPAGE_EUC_KR:
        return "EUC-KR";
    case SESSION_CODEPAGE_JOHAB:
        return "JOHAB";
    case SESSION_CODEPAGE_CP932:
        return "CP932";
    case SESSION_CODEPAGE_EUC_JP:
        return "EUC-JP";
    case SESSION_CODEPAGE_CP936:
        return "CP936";
    case SESSION_CODEPAGE_GB18030:
        return "GB18030";
    case SESSION_CODEPAGE_CP950:
        return "CP950";
    case SESSION_CODEPAGE_CP1251:
        return "CP1251";
    case SESSION_CODEPAGE_CP850:
        return "CP850";
    case SESSION_CODEPAGE_CP852:
        return "CP852";
    case SESSION_CODEPAGE_AUTO:
        return "AUTO";
    default:
        return "Unknown";
    }
}

const char *session_codepage_iconv_name(session_codepage_t codepage)
{
    switch (codepage) {
    case SESSION_CODEPAGE_UTF8:
        return nullptr; /* No conversion needed */
    case SESSION_CODEPAGE_CP437:
        return "CP437//TRANSLIT";
    case SESSION_CODEPAGE_CP949:
        return "CP949//TRANSLIT";
    case SESSION_CODEPAGE_EUC_KR:
        return "EUC-KR//TRANSLIT";
    case SESSION_CODEPAGE_JOHAB:
        return "JOHAB//TRANSLIT";
    case SESSION_CODEPAGE_CP932:
        return "CP932//TRANSLIT";
    case SESSION_CODEPAGE_EUC_JP:
        return "EUC-JP//TRANSLIT";
    case SESSION_CODEPAGE_CP936:
        return "CP936//TRANSLIT";
    case SESSION_CODEPAGE_GB18030:
        return "GB18030//TRANSLIT";
    case SESSION_CODEPAGE_CP950:
        return "CP950//TRANSLIT";
    case SESSION_CODEPAGE_CP1251:
        return "CP1251//TRANSLIT";
    case SESSION_CODEPAGE_CP850:
        return "CP850//TRANSLIT";
    case SESSION_CODEPAGE_CP852:
        return "CP852//TRANSLIT";
    case SESSION_CODEPAGE_AUTO:
        return nullptr; /* Resolved dynamically */
    default:
        return nullptr;
    }
}

static bool session_codepage_is_disallowed_c1(session_codepage_t codepage,
                                              unsigned char byte)
{
    switch (codepage) {
    case SESSION_CODEPAGE_EUC_KR:
        return byte >= 0x80U && byte <= 0x9FU;
    case SESSION_CODEPAGE_EUC_JP:
        return (byte >= 0x80U && byte <= 0x8DU) ||
               (byte >= 0x90U && byte <= 0x9FU);
    case SESSION_CODEPAGE_CP950:
        return byte == 0x80U;
    default:
        return false;
    }
}

size_t session_codepage_to_utf8(session_codepage_t codepage,
                                const unsigned char *input, size_t input_length,
                                char *output, size_t output_capacity)
{
    if (input == nullptr || input_length == 0U || output == nullptr ||
        output_capacity == 0U) {
        return 0U;
    }

    if (codepage == SESSION_CODEPAGE_UTF8) {
        size_t to_copy =
            input_length < output_capacity ? input_length : output_capacity;
        memcpy(output, input, to_copy);
        return to_copy;
    }

    /* Fast lossless path for built-in single-byte code pages. */
    const uint16_t *table = session_single_byte_table(codepage);
    if (table != nullptr) {
        size_t out_used = 0U;
        for (size_t idx = 0U; idx < input_length && out_used < output_capacity;
             ++idx) {
            const unsigned char ch = input[idx];
            if (ch < 0x80U) {
                output[out_used++] = (char)ch;
            } else {
                char encoded[4];
                size_t len = session_encode_utf8_codepoint(
                    table[ch - 0x80U], encoded, sizeof(encoded));
                if (len == 0U || out_used + len > output_capacity) {
                    break;
                }
                memcpy(output + out_used, encoded, len);
                out_used += len;
            }
        }
        return out_used;
    }

    iconv_t descriptor = session_codepage_iconv_open(codepage, true);
    if (descriptor == (iconv_t)(-1)) {
        return 0U;
    }

    const char *input_cursor = (const char *)input;
    size_t input_remaining = input_length;
    char *output_cursor = output;
    size_t output_remaining = output_capacity;

    while (input_remaining > 0U && output_remaining > 0U) {
        /* Reject standalone C1 bytes that glibc EUC-KR/EUC-JP/CP950 pass
         * through as U+008x; none of these bytes can appear as valid trail
         * bytes in those encodings, so splitting before them preserves valid
         * multi-byte characters and matches session_codepage_byte_to_utf8(). */
        if (session_codepage_is_disallowed_c1(
                codepage, (unsigned char)input_cursor[0])) {
            *output_cursor++ = '?';
            --output_remaining;
            ++input_cursor;
            --input_remaining;
            continue;
        }

        size_t chunk_len = 0U;
        while (chunk_len < input_remaining &&
               !session_codepage_is_disallowed_c1(
                   codepage, (unsigned char)input_cursor[chunk_len])) {
            ++chunk_len;
        }
        const bool has_more_after_chunk = chunk_len < input_remaining;

        const char *chunk_cursor = input_cursor;
        size_t chunk_remaining = chunk_len;
        size_t result = iconv(descriptor, (char **)&chunk_cursor,
                              &chunk_remaining, &output_cursor,
                              &output_remaining);
        const size_t consumed = chunk_len - chunk_remaining;
        input_cursor += consumed;
        input_remaining -= consumed;

        if (result != (size_t)-1) {
            continue;
        }
        if (errno == E2BIG) {
            /* Keep all complete UTF-8 characters converted so far. */
            break;
        }
        if (errno == EILSEQ) {
            if (output_remaining == 0U) {
                break;
            }
            *output_cursor++ = '?';
            --output_remaining;
            ++input_cursor;
            --input_remaining;
            continue;
        }
        if (errno == EINVAL) {
            if (output_remaining == 0U) {
                break;
            }
            *output_cursor++ = '?';
            --output_remaining;
            if (has_more_after_chunk) {
                /* Incomplete lead byte immediately preceding a disallowed C1
                 * byte: advance past the lead byte and continue decoding. */
                ++input_cursor;
                --input_remaining;
                continue;
            }
            /* Incomplete trailing multi-byte sequence at end of buffer. */
            break;
        }
        break;
    }

    iconv_close(descriptor);
    return output_capacity - output_remaining;
}

/* Strict RFC 3629 UTF-8 validation.
 * Sets *has_multibyte_out if at least one valid multi-byte character was seen.
 * Sets *truncated_prefix_out if the entire buffer is valid UTF-8 except for an
 * incomplete multi-byte sequence at the tail (1..3 bytes). */
static bool session_utf8_check(const unsigned char *input, size_t input_length,
                               bool *has_multibyte_out,
                               bool *truncated_prefix_out)
{
    if (has_multibyte_out != nullptr) {
        *has_multibyte_out = false;
    }
    if (truncated_prefix_out != nullptr) {
        *truncated_prefix_out = false;
    }
    if (input == nullptr || input_length == 0U) {
        return true;
    }

    size_t i = 0U;
    while (i < input_length) {
        const unsigned char lead = input[i];
        if (lead < 0x80U) {
            ++i;
            continue;
        }

        size_t expected = 0U;
        unsigned char b1_lo = 0x80U;
        unsigned char b1_hi = 0xBFU;
        if (lead >= 0xC2U && lead <= 0xDFU) {
            expected = 2U;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            expected = 3U;
            if (lead == 0xE0U) {
                b1_lo = 0xA0U;
            } else if (lead == 0xEDU) {
                b1_hi = 0x9FU;
            }
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            expected = 4U;
            if (lead == 0xF0U) {
                b1_lo = 0x90U;
            } else if (lead == 0xF4U) {
                b1_hi = 0x8FU;
            }
        } else {
            return false;
        }

        const size_t avail = input_length - i;
        if (avail < expected) {
            /* Validate every continuation byte present in the truncated tail. */
            if (avail >= 2U &&
                (input[i + 1U] < b1_lo || input[i + 1U] > b1_hi)) {
                return false;
            }
            for (size_t k = 2U; k < avail; ++k) {
                if (input[i + k] < 0x80U || input[i + k] > 0xBFU) {
                    return false;
                }
            }
            if (truncated_prefix_out != nullptr) {
                *truncated_prefix_out = true;
            }
            return false;
        }

        if (input[i + 1U] < b1_lo || input[i + 1U] > b1_hi) {
            return false;
        }
        for (size_t k = 2U; k < expected; ++k) {
            if (input[i + k] < 0x80U || input[i + k] > 0xBFU) {
                return false;
            }
        }

        if (has_multibyte_out != nullptr) {
            *has_multibyte_out = true;
        }
        i += expected;
    }

    return true;
}

static bool session_detect_gb18030_4byte(const unsigned char *input,
                                         size_t input_length)
{
    size_t quad_count = 0U;
    size_t idx = 0U;
    while (idx < input_length) {
        const unsigned char b0 = input[idx];
        if (b0 < 0x80U) {
            ++idx;
            continue;
        }
        if (b0 >= 0x81U && b0 <= 0xFEU && idx + 1U < input_length) {
            const unsigned char b1 = input[idx + 1U];
            if (b1 >= 0x30U && b1 <= 0x39U) {
                if (idx + 3U < input_length && input[idx + 2U] >= 0x81U &&
                    input[idx + 2U] <= 0xFEU && input[idx + 3U] >= 0x30U &&
                    input[idx + 3U] <= 0x39U) {
                    ++quad_count;
                    idx += 4U;
                    continue;
                }
                return false;
            }
            if ((b1 >= 0x40U && b1 <= 0x7EU) || (b1 >= 0x80U && b1 <= 0xFEU)) {
                idx += 2U;
                continue;
            }
        }
        return false;
    }
    return quad_count > 0U;
}

static int session_score_cp949(const unsigned char *input, size_t input_length)
{
    int score = 0;
    size_t pairs = 0U;
    size_t hangul = 0U;
    size_t ext_hangul = 0U;
    size_t jamo = 0U;
    size_t hanja = 0U;
    size_t rare_sym = 0U;

    for (size_t idx = 0U; idx < input_length;) {
        const unsigned char c = input[idx];
        if (c < 0x80U) {
            ++idx;
            continue;
        }
        if (idx + 1U >= input_length) {
            return -1;
        }
        const unsigned char t = input[idx + 1U];
        const bool ext_trail = (t >= 0x41U && t <= 0x5AU) ||
                               (t >= 0x61U && t <= 0x7AU) ||
                               (t >= 0x81U && t <= 0xFEU);
        const bool ext_trail_lo = (t >= 0x41U && t <= 0x5AU) ||
                                  (t >= 0x61U && t <= 0x7AU) ||
                                  (t >= 0x81U && t <= 0xA0U);
        if (c >= 0xB0U && c <= 0xC8U && t >= 0xA1U && t <= 0xFEU) {
            ++hangul;
            ++pairs;
            score += 6;
        } else if (c == 0xA4U && t >= 0xA1U && t <= 0xD3U) {
            ++jamo;
            ++pairs;
            score += 5;
        } else if (c >= 0xA1U && c <= 0xA3U && t >= 0xA1U && t <= 0xFEU) {
            ++pairs;
            score += 3;
        } else if ((c == 0xA4U && t >= 0xD4U && t <= 0xFEU) ||
                   (c >= 0xA5U && c <= 0xACU && t >= 0xA1U && t <= 0xFEU)) {
            ++rare_sym;
            ++pairs;
            score += 1;
        } else if (c >= 0xCAU && c <= 0xFDU && t >= 0xA1U && t <= 0xFEU) {
            ++hanja;
            ++pairs;
            score += (c >= 0xF8U) ? 4 : 1;
        } else if ((c >= 0x81U && c <= 0xA0U && ext_trail) ||
                   (c >= 0xA1U && c <= 0xC5U && ext_trail_lo) ||
                   (c == 0xC6U && t >= 0x41U && t <= 0x52U)) {
            ++ext_hangul;
            ++pairs;
            score += 2;
        } else {
            return -1;
        }
        idx += 2U;
    }

    if (pairs == 0U) {
        return -1;
    }
    if (hangul == 0U && jamo == 0U && ext_hangul == 0U) {
        score -= (int)(3U * hanja);
    }
    if (hangul > 0U && ext_hangul > 0U && rare_sym == 0U) {
        score += (int)(4U * ext_hangul);
    }
    if (hangul > 0U && jamo > 0U) {
        score += (int)(3U * jamo);
    }
    return score;
}

static int session_score_euc_jp(const unsigned char *input, size_t input_length)
{
    int score = 0;
    size_t pairs = 0U;
    size_t kana = 0U;
    size_t ss = 0U;

    for (size_t idx = 0U; idx < input_length;) {
        const unsigned char c = input[idx];
        if (c < 0x80U) {
            ++idx;
            continue;
        }
        if (c == 0x8EU) {
            if (idx + 1U >= input_length || input[idx + 1U] < 0xA1U ||
                input[idx + 1U] > 0xDFU) {
                return -1;
            }
            ++ss;
            ++pairs;
            score += 10;
            idx += 2U;
            continue;
        }
        if (c == 0x8FU) {
            if (idx + 2U >= input_length || input[idx + 1U] < 0xA1U ||
                input[idx + 1U] > 0xFEU || input[idx + 2U] < 0xA1U ||
                input[idx + 2U] > 0xFEU) {
                return -1;
            }
            ++ss;
            ++pairs;
            score += 12;
            idx += 3U;
            continue;
        }
        if (idx + 1U >= input_length) {
            return -1;
        }
        const unsigned char t = input[idx + 1U];
        if (c == 0xA4U && t >= 0xA1U && t <= 0xF3U) {
            ++kana;
            ++pairs;
            score += (t >= 0xD4U) ? 9 : 4;
        } else if (c == 0xA5U && t >= 0xA1U && t <= 0xF6U) {
            ++kana;
            ++pairs;
            score += 9;
        } else if (((c >= 0xA1U && c <= 0xA8U) ||
                    (c >= 0xB0U && c <= 0xF4U)) &&
                   t >= 0xA1U && t <= 0xFEU) {
            ++pairs;
            score += 2;
        } else {
            return -1;
        }
        idx += 2U;
    }

    if (pairs == 0U || (kana == 0U && ss == 0U)) {
        return -1;
    }
    return score;
}

static int session_score_cp932(const unsigned char *input, size_t input_length)
{
    int score = 0;
    size_t dbcs = 0U;
    size_t halfk = 0U;

    for (size_t idx = 0U; idx < input_length;) {
        const unsigned char c = input[idx];
        if (c < 0x80U) {
            ++idx;
            continue;
        }
        if (c >= 0xA1U && c <= 0xDFU) {
            ++halfk;
            score += 1;
            ++idx;
            continue;
        }
        if ((c >= 0x81U && c <= 0x9FU) || (c >= 0xE0U && c <= 0xFCU)) {
            if (idx + 1U >= input_length) {
                return -1;
            }
            const unsigned char t = input[idx + 1U];
            if ((t >= 0x40U && t <= 0x7EU) || (t >= 0x80U && t <= 0xFCU)) {
                ++dbcs;
                if ((c == 0x82U && t >= 0x9FU && t <= 0xF1U) ||
                    (c == 0x83U && t >= 0x40U && t <= 0x96U)) {
                    score += 10;
                } else if (c == 0x81U && t >= 0x40U && t <= 0xACU) {
                    score += 8;
                } else if (t == 0x40U || t == 0x80U ||
                           (t >= 0x5BU && t <= 0x60U) ||
                           (t >= 0x7BU && t <= 0x7EU)) {
                    score += 8;
                } else {
                    score += 4;
                }
                idx += 2U;
                continue;
            }
        }
        return -1;
    }

    /* A single isolated byte in 0xA1..0xDF is ambiguous with a truncated
     * EUC/CP949/GBK lead byte; require at least two half-width katakana or
     * a real 2-byte Shift-JIS character. */
    if (dbcs == 0U && halfk < 2U) {
        return -1;
    }
    return score;
}

static int session_score_cp936(const unsigned char *input, size_t input_length)
{
    int score = 0;
    size_t pairs = 0U;
    size_t gb_l1_lo = 0U;
    size_t gb_l1_hi = 0U;
    size_t gb_l2 = 0U;

    for (size_t idx = 0U; idx < input_length;) {
        const unsigned char c = input[idx];
        if (c < 0x80U || c == 0x80U) {
            ++idx;
            continue;
        }
        if (idx + 1U >= input_length) {
            return -1;
        }
        const unsigned char t = input[idx + 1U];
        if (c >= 0xB0U && c <= 0xC8U && t >= 0xA1U && t <= 0xFEU) {
            ++gb_l1_lo;
            ++pairs;
            score += 4;
        } else if (c >= 0xC9U && c <= 0xD7U && t >= 0xA1U && t <= 0xFEU &&
                   !(c == 0xD7U && t >= 0xFAU)) {
            ++gb_l1_hi;
            ++pairs;
            score += 8;
        } else if (c >= 0xD8U && c <= 0xF7U && t >= 0xA1U && t <= 0xFEU) {
            ++gb_l2;
            ++pairs;
            score += 6;
        } else if (c >= 0xA1U && c <= 0xA9U && t >= 0xA1U && t <= 0xFEU) {
            ++pairs;
            score += 2;
        } else if ((c >= 0x81U && c <= 0xA0U &&
                    ((t >= 0x40U && t <= 0x7EU) ||
                     (t >= 0x80U && t <= 0xFEU))) ||
                   (c >= 0xA8U && c <= 0xFEU &&
                    ((t >= 0x40U && t <= 0x7EU) ||
                     (t >= 0x80U && t <= 0xA0U)))) {
            ++pairs;
            score += 2;
        } else {
            return -1;
        }
        idx += 2U;
    }

    if (pairs == 0U) {
        return -1;
    }
    if (gb_l1_hi + gb_l2 > 0U) {
        score += (int)(2U * (gb_l1_lo + gb_l1_hi + gb_l2));
    }
    return score;
}

static int session_score_cp950(const unsigned char *input, size_t input_length)
{
    int score = 0;
    size_t pairs = 0U;
    size_t lo_trail = 0U;

    for (size_t idx = 0U; idx < input_length;) {
        const unsigned char c = input[idx];
        if (c < 0x80U) {
            ++idx;
            continue;
        }
        if (idx + 1U >= input_length) {
            return -1;
        }
        const unsigned char t = input[idx + 1U];
        const bool lead_ok =
            (c >= 0xA1U && c <= 0xC6U) || (c >= 0xC9U && c <= 0xF9U);
        const bool trail_lo = (t >= 0x40U && t <= 0x7EU);
        const bool trail_hi = (t >= 0xA1U && t <= 0xFEU);
        if (!lead_ok || (!trail_lo && !trail_hi)) {
            return -1;
        }
        ++pairs;
        if (trail_lo) {
            ++lo_trail;
            score += (c >= 0xA4U && c <= 0xC6U) ? 10 : 8;
        } else {
            score += (c >= 0xA4U && c <= 0xAFU) ? 5 : 3;
        }
        idx += 2U;
    }

    if (pairs == 0U) {
        return -1;
    }
    if (lo_trail == 0U) {
        int cap = (int)(2U * pairs);
        if (score > cap) {
            score = cap;
        }
    }
    return score;
}

session_codepage_t session_codepage_detect_auto(const unsigned char *input,
                                                size_t input_length)
{
    if (input == nullptr || input_length == 0U) {
        return SESSION_CODEPAGE_UTF8;
    }

    /* Fast strict UTF-8 validation (rejects overlongs, surrogates, > U+10FFFF). */
    if (session_utf8_check(input, input_length, nullptr, nullptr)) {
        return SESSION_CODEPAGE_UTF8;
    }

    /* Unambiguous 4-byte GB18030 sequences before generic detectors. */
    if (session_detect_gb18030_4byte(input, input_length)) {
        return SESSION_CODEPAGE_GB18030;
    }

#ifdef SSH_CHATTER_HAVE_UCHARDET
    uchardet_t ud = uchardet_new();
    if (ud != nullptr) {
        if (uchardet_handle_data(ud, (const char *)input, input_length) == 0) {
            uchardet_data_end(ud);
            const char *charset = uchardet_get_charset(ud);
            if (charset != nullptr && charset[0] != '\0') {
                session_codepage_t result = SESSION_CODEPAGE_AUTO;
                if (strcasecmp(charset, "UTF-8") == 0) {
                    result = SESSION_CODEPAGE_UTF8;
                } else if (strncasecmp(charset, "EUC-KR", 6) == 0 ||
                           strncasecmp(charset, "CP949", 5) == 0 ||
                           strncasecmp(charset, "UHC", 3) == 0) {
                    /* uchardet labels both EUC-KR and CP949 as "EUC-KR";
                     * CP949 is a strict superset for decoding. */
                    result = SESSION_CODEPAGE_CP949;
                } else if (strncasecmp(charset, "JOHAB", 5) == 0) {
                    result = SESSION_CODEPAGE_JOHAB;
                } else if (strncasecmp(charset, "EUC-JP", 6) == 0) {
                    result = SESSION_CODEPAGE_EUC_JP;
                } else if (strncasecmp(charset, "SHIFT_JIS", 9) == 0 ||
                           strncasecmp(charset, "CP932", 5) == 0 ||
                           strncasecmp(charset, "SJIS", 4) == 0) {
                    result = SESSION_CODEPAGE_CP932;
                } else if (strncasecmp(charset, "GB18030", 7) == 0) {
                    result = SESSION_CODEPAGE_CP936;
                } else if (strncasecmp(charset, "GB2312", 6) == 0 ||
                           strncasecmp(charset, "GBK", 3) == 0 ||
                           strncasecmp(charset, "CP936", 5) == 0) {
                    result = SESSION_CODEPAGE_CP936;
                } else if (strncasecmp(charset, "BIG5", 4) == 0 ||
                           strncasecmp(charset, "CP950", 5) == 0) {
                    result = SESSION_CODEPAGE_CP950;
                } else if (strncasecmp(charset, "KOI8-R", 6) == 0 ||
                           strncasecmp(charset, "CP1251", 6) == 0 ||
                           strncasecmp(charset, "WINDOWS-1251", 12) == 0) {
                    result = SESSION_CODEPAGE_CP1251;
                } else if (strncasecmp(charset, "CP437", 5) == 0) {
                    result = SESSION_CODEPAGE_CP437;
                } else if (strncasecmp(charset, "CP850", 5) == 0) {
                    result = SESSION_CODEPAGE_CP850;
                } else if (strncasecmp(charset, "CP852", 5) == 0) {
                    result = SESSION_CODEPAGE_CP852;
                }
                if (result != SESSION_CODEPAGE_AUTO) {
                    uchardet_delete(ud);
                    return result;
                }
            }
        }
        uchardet_delete(ud);
    }
#endif

    /* Pure-C structural and range-weighted scoring across East Asian encodings. */
    const struct {
        session_codepage_t codepage;
        int score;
    } candidates[] = {
        {SESSION_CODEPAGE_CP949, session_score_cp949(input, input_length)},
        {SESSION_CODEPAGE_EUC_JP, session_score_euc_jp(input, input_length)},
        {SESSION_CODEPAGE_CP932, session_score_cp932(input, input_length)},
        {SESSION_CODEPAGE_CP936, session_score_cp936(input, input_length)},
        {SESSION_CODEPAGE_CP950, session_score_cp950(input, input_length)},
    };

    session_codepage_t best = SESSION_CODEPAGE_UTF8;
    int best_score = 0;
    for (size_t idx = 0U; idx < sizeof(candidates) / sizeof(candidates[0]);
         ++idx) {
        if (candidates[idx].score > best_score) {
            best_score = candidates[idx].score;
            best = candidates[idx].codepage;
        }
    }

    return best;
}

session_codepage_t session_codepage_detect_stream(const unsigned char *input,
                                                  size_t input_length,
                                                  bool *incomplete_out)
{
    if (incomplete_out != nullptr) {
        *incomplete_out = false;
    }
    if (input == nullptr || input_length == 0U) {
        return SESSION_CODEPAGE_AUTO;
    }

    bool has_multibyte = false;
    bool truncated_utf8 = false;
    if (session_utf8_check(input, input_length, &has_multibyte,
                           &truncated_utf8)) {
        if (!has_multibyte) {
            /* Pure ASCII cannot distinguish UTF-8 from ASCII-compatible codepages. */
            if (incomplete_out != nullptr) {
                *incomplete_out = true;
            }
            return SESSION_CODEPAGE_AUTO;
        }
        return SESSION_CODEPAGE_UTF8;
    }

    if (truncated_utf8) {
        if (incomplete_out != nullptr) {
            *incomplete_out = true;
        }
        return SESSION_CODEPAGE_AUTO;
    }

    /* Find first non-ASCII byte and inspect incomplete multi-byte tails. */
    size_t first_high = input_length;
    for (size_t idx = 0U; idx < input_length; ++idx) {
        if (input[idx] >= 0x80U) {
            first_high = idx;
            break;
        }
    }

    /* Wait for at least 2 bytes after the first high byte (e.g., lead + trail). */
    if (first_high == input_length || input_length - first_high < 2U) {
        if (incomplete_out != nullptr) {
            *incomplete_out = true;
        }
        return SESSION_CODEPAGE_AUTO;
    }

    /* Wait for completion of a 3-byte EUC-JP SS3 or 4-byte GB18030 prefix. */
    const size_t tail_len = input_length - first_high;
    const unsigned char b0 = input[first_high];
    const unsigned char b1 = input[first_high + 1U];
    if (b0 == 0x8FU && tail_len == 2U && b1 >= 0xA1U && b1 <= 0xFEU) {
        if (incomplete_out != nullptr) {
            *incomplete_out = true;
        }
        return SESSION_CODEPAGE_AUTO;
    }
    if (b0 >= 0x81U && b0 <= 0xFEU && b1 >= 0x30U && b1 <= 0x39U) {
        if (tail_len == 2U || (tail_len == 3U && input[first_high + 2U] >= 0x81U &&
                               input[first_high + 2U] <= 0xFEU)) {
            if (incomplete_out != nullptr) {
                *incomplete_out = true;
            }
            return SESSION_CODEPAGE_AUTO;
        }
    }

    return session_codepage_detect_auto(input, input_length);
}

size_t session_utf8_to_codepage_chunk(session_codepage_t codepage,
                                      const char *input, size_t input_length,
                                      size_t *consumed_out, char *output,
                                      size_t output_capacity)
{
    if (consumed_out != nullptr) {
        *consumed_out = 0U;
    }
    if (input == nullptr || input_length == 0U || output == nullptr ||
        output_capacity == 0U) {
        return 0U;
    }

    if (codepage == SESSION_CODEPAGE_UTF8 ||
        codepage == SESSION_CODEPAGE_AUTO) {
        size_t to_copy =
            input_length < output_capacity ? input_length : output_capacity;
        /* Avoid splitting a multi-byte UTF-8 sequence when truncating. */
        if (to_copy < input_length) {
            size_t boundary = 0U;
            while (boundary < to_copy) {
                size_t step = session_utf8_sequence_len(
                    (const unsigned char *)input + boundary,
                    input_length - boundary);
                if (boundary + step > to_copy) {
                    break;
                }
                boundary += step;
            }
            to_copy = boundary;
        }
        if (to_copy > 0U) {
            memcpy(output, input, to_copy);
        }
        if (consumed_out != nullptr) {
            *consumed_out = to_copy;
        }
        return to_copy;
    }

    iconv_t descriptor = session_codepage_iconv_open(codepage, false);
    if (descriptor == (iconv_t)(-1)) {
        return 0U;
    }

    const char *input_cursor = input;
    size_t input_remaining = input_length;
    char *output_cursor = output;
    size_t output_remaining = output_capacity;
    bool hit_e2big = false;

    while (input_remaining > 0U) {
        size_t result = iconv(descriptor, (char **)&input_cursor,
                              &input_remaining, &output_cursor,
                              &output_remaining);
        if (result != (size_t)-1) {
            break;
        }
        if (errno == E2BIG) {
            hit_e2big = true;
            break;
        }
        if (errno == EILSEQ || errno == EINVAL) {
            if (output_remaining == 0U) {
                hit_e2big = true;
                break;
            }
            size_t step = session_utf8_sequence_len(
                (const unsigned char *)input_cursor, input_remaining);
            if (step == 0U || step > input_remaining) {
                step = 1U;
            }
            *output_cursor++ = '?';
            --output_remaining;
            input_cursor += step;
            input_remaining -= step;
            continue;
        }
        break;
    }

    if (!hit_e2big && input_remaining == 0U) {
        (void)iconv(descriptor, nullptr, nullptr, &output_cursor,
                    &output_remaining);
    }

    iconv_close(descriptor);
    if (consumed_out != nullptr) {
        *consumed_out = (size_t)(input_cursor - input);
    }
    return output_capacity - output_remaining;
}

size_t session_utf8_to_codepage(session_codepage_t codepage, const char *input,
                                size_t input_length, char *output,
                                size_t output_capacity)
{
    return session_utf8_to_codepage_chunk(codepage, input, input_length,
                                          nullptr, output, output_capacity);
}
