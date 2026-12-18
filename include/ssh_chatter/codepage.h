#ifndef SSH_CHATTER_CODEPAGE_H
#define SSH_CHATTER_CODEPAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Supported code pages for retro terminal encoding.
 *
 * NOTE: Enum values 0..7 (UTF8 through CP852) map to persisted chat room IDs
 * (`room_id = codepage + 1`, with CP437 routed to main). Keep their numeric
 * values stable and map additional encodings onto existing room slots via
 * session_codepage_room_id().
 */
typedef enum session_codepage {
    SESSION_CODEPAGE_UTF8 = 0, /* UTF-8 (default, no conversion) */
    SESSION_CODEPAGE_CP437,    /* English/Western (IBM PC) */
    SESSION_CODEPAGE_CP949,    /* Korean (Unified Hangul Code / MS949) */
    SESSION_CODEPAGE_CP932,    /* Japanese (Shift-JIS / Windows-31J) */
    SESSION_CODEPAGE_CP936,    /* Simplified Chinese (GBK) */
    SESSION_CODEPAGE_CP1251,   /* Russian (Cyrillic) */
    SESSION_CODEPAGE_CP850,    /* Western European (DOS Latin 1) */
    SESSION_CODEPAGE_CP852,    /* Central European (DOS Latin 2) */
    SESSION_CODEPAGE_EUC_KR,   /* Korean (EUC-KR / KS X 1001) */
    SESSION_CODEPAGE_JOHAB,    /* Korean (Johab / CP1361) */
    SESSION_CODEPAGE_EUC_JP,   /* Japanese (EUC-JP / JIS X 0208+0201+0212) */
    SESSION_CODEPAGE_GB18030,  /* Simplified Chinese (GB18030, 2 & 4-byte) */
    SESSION_CODEPAGE_CP950,    /* Traditional Chinese (Big5 / CP950) */
    SESSION_CODEPAGE_AUTO,     /* Automatically detect encoding */
    SESSION_CODEPAGE_COUNT
} session_codepage_t;

/**
 * Context for multi-byte code page conversions (up to 4-byte sequences such
 * as EUC-JP SS3 and GB18030).
 */
typedef struct session_codepage_context {
    unsigned char
        lead_byte; /* First byte of an active multi-byte sequence */
    int state; /* 0 = idle, 1..3 = buffered bytes awaiting sequence completion */
    unsigned char pending[4]; /* Buffered bytes for multi-byte sequences */
} session_codepage_context_t;

/**
 * Convert a single byte from the specified code page to UTF-8, using a context for multi-byte handling
 *
 * @param codepage The source code page
 * @param context Pointer to the codepage context (must be initialized to {0,0} for new conversions)
 * @param byte The byte to convert
 * @param output Buffer to store UTF-8 output (must be at least 8 bytes)
 * @param capacity Size of output buffer
 * @return Number of bytes written to output, or 0 on error
 */
size_t session_codepage_byte_to_utf8(session_codepage_t codepage,
                                     session_codepage_context_t *context,
                                     unsigned char byte, char *output,
                                     size_t capacity);

/**
 * Get the default code page for a UI language
 * 
 * @param language The UI language
 * @return The appropriate code page for that language
 */
session_codepage_t session_codepage_for_language(int language);

/**
 * Get the UI language typically paired with a code page, or
 * SESSION_UI_LANGUAGE_COUNT when the code page is not language-specific.
 */
int session_codepage_language(session_codepage_t codepage);

/**
 * True for East Asian multi-byte code pages (CP949, EUC-KR, JOHAB, CP932,
 * EUC-JP, CP936, GB18030, CP950).
 */
bool session_codepage_is_east_asian(session_codepage_t codepage);

/**
 * Map a code page onto its canonical multilingual chat room ID (0 for main/CP437,
 * 1 for UTF-8, 3..8 for legacy code page families). Always fits within
 * CHAT_ROOM_MAX_ID so persisted user_data_record_t layouts remain stable.
 */
uint8_t session_codepage_room_id(session_codepage_t codepage);

/**
 * Parse a code page name or alias (e.g. "cp949", "euc-kr", "johab", "sjis",
 * "euc-jp", "gbk", "gb18030", "big5", "cp950", "auto") into a code page enum.
 */
bool session_codepage_from_name(const char *name, session_codepage_t *out);

/**
 * Get the name of a code page
 * 
 * @param codepage The code page
 * @return String name of the code page
 */
const char *session_codepage_name(session_codepage_t codepage);

/**
 * Get the iconv encoding name for a code page
 * 
 * @param codepage The code page
 * @return String encoding name for use with iconv, or NULL for UTF-8
 */
const char *session_codepage_iconv_name(session_codepage_t codepage);

/**
 * Convert bytes from a code page to UTF-8 using iconv
 * This handles multi-byte sequences properly (e.g., CP949, EUC-KR, JOHAB,
 * CP932, EUC-JP, CP936, GB18030, CP950). Invalid sequences are replaced
 * with '?' instead of discarding the remainder of the buffer.
 * 
 * @param codepage The source code page
 * @param input Input bytes in the specified code page
 * @param input_length Number of input bytes
 * @param output Buffer to store UTF-8 output
 * @param output_capacity Size of output buffer
 * @return Number of bytes written to output, or 0 on error
 */
size_t session_codepage_to_utf8(session_codepage_t codepage,
                                const unsigned char *input, size_t input_length,
                                char *output, size_t output_capacity);

/**
 * Convert bytes from UTF-8 to a specified code page using iconv with
 * transliteration (`//TRANSLIT`) where supported, replacing any remaining
 * unconvertible codepoints with a single '?'.
 * 
 * @param codepage The target code page
 * @param input Input bytes in UTF-8
 * @param input_length Number of input bytes
 * @param output Buffer to store output in the specified code page
 * @param output_capacity Size of output buffer
 * @return Number of bytes written to output, or 0 on error
 */
size_t session_utf8_to_codepage(session_codepage_t codepage, const char *input,
                                size_t input_length, char *output,
                                size_t output_capacity);

/**
 * Incremental UTF-8 -> code page conversion for chunked output writers.
 * Uses transliteration (`//TRANSLIT`) where supported and replaces conversion
 * errors with a single '?' per unconvertible codepoint. Converts as many
 * complete UTF-8 codepoints as fit in output_capacity and reports how many
 * input bytes were consumed in *consumed_out.
 * Returns the number of output bytes written.
 */
size_t session_utf8_to_codepage_chunk(session_codepage_t codepage,
                                      const char *input, size_t input_length,
                                      size_t *consumed_out, char *output,
                                      size_t output_capacity);

/**
 * Automatically detect the code page of the given input bytes.
 * Returns SESSION_CODEPAGE_UTF8 if detection fails or input is already UTF-8.
 */
session_codepage_t session_codepage_detect_auto(const unsigned char *input,
                                                size_t input_length);

/**
 * Streaming auto-detection for interactive byte-by-byte input.
 * When input ends in a truncated UTF-8 prefix or a lone high byte that cannot
 * yet distinguish UTF-8 from a multi-byte legacy encoding, sets *incomplete_out
 * to true and returns SESSION_CODEPAGE_AUTO so the caller can wait for more
 * bytes before locking in the session code page.
 */
session_codepage_t session_codepage_detect_stream(const unsigned char *input,
                                                  size_t input_length,
                                                  bool *incomplete_out);

#endif /* SSH_CHATTER_CODEPAGE_H */
