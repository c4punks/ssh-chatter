/**
 * @file test_codepage.c
 * @desc Unit tests for src/codepage.c: retro codepage names/aliases,
 *       per-language defaults, room mapping, byte-at-a-time decoding
 *       (single-byte tables and stateful 2/3/4-byte East Asian MBCS),
 *       iconv buffer & chunk conversion, error recovery, and auto-detection.
 */
#include "ssh_chatter/host.h"
#include "ssh_chatter/codepage.h"

#include "test_harness.h"

/* Decode a whole buffer one byte at a time, as the session input path does. */
static size_t decode_bytes_len(session_codepage_t codepage,
                               const unsigned char *input, size_t input_len,
                               char *output, size_t capacity)
{
    session_codepage_context_t context = {0};
    size_t used = 0U;
    for (size_t idx = 0U; idx < input_len; ++idx) {
        used += session_codepage_byte_to_utf8(codepage, &context, input[idx],
                                              output + used, capacity - used);
    }
    output[used] = '\0';
    return used;
}

static size_t decode_bytes(session_codepage_t codepage, const char *input,
                           char *output, size_t capacity)
{
    return decode_bytes_len(codepage, (const unsigned char *)input,
                            strlen(input), output, capacity);
}

TEST(codepage_names_and_aliases)
{
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_UTF8), "UTF-8");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_CP437), "CP437");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_CP949), "CP949");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_EUC_KR), "EUC-KR");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_JOHAB), "JOHAB");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_CP932), "CP932");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_EUC_JP), "EUC-JP");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_CP936), "CP936");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_GB18030), "GB18030");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_CP950), "CP950");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_AUTO), "AUTO");
    CHECK_STR_EQ(session_codepage_name(SESSION_CODEPAGE_COUNT), "Unknown");

    session_codepage_t parsed = SESSION_CODEPAGE_COUNT;
    CHECK(session_codepage_from_name("euc-kr", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_EUC_KR);
    CHECK(session_codepage_from_name("UHC", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_CP949);
    CHECK(session_codepage_from_name("johab", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_JOHAB);
    CHECK(session_codepage_from_name("shift_jis", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_CP932);
    CHECK(session_codepage_from_name("euc-jp", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_EUC_JP);
    CHECK(session_codepage_from_name("gbk", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_CP936);
    CHECK(session_codepage_from_name("gb18030", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_GB18030);
    CHECK(session_codepage_from_name("big5", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_CP950);
    CHECK(session_codepage_from_name("auto", &parsed));
    CHECK_EQ(parsed, SESSION_CODEPAGE_AUTO);
    CHECK(!session_codepage_from_name("bogus", &parsed));
}

TEST(iconv_names_and_room_mapping)
{
    CHECK(session_codepage_iconv_name(SESSION_CODEPAGE_UTF8) == NULL);
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_CP949),
                 "CP949//TRANSLIT");
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_EUC_KR),
                 "EUC-KR//TRANSLIT");
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_JOHAB),
                 "JOHAB//TRANSLIT");
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_EUC_JP),
                 "EUC-JP//TRANSLIT");
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_GB18030),
                 "GB18030//TRANSLIT");
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_CP950),
                 "CP950//TRANSLIT");
    CHECK_STR_EQ(session_codepage_iconv_name(SESSION_CODEPAGE_CP1251),
                 "CP1251//TRANSLIT");

    /* Room IDs for all East Asian encodings stay inside CHAT_ROOM_MAX_ID. */
    CHECK_EQ(session_codepage_room_id(SESSION_CODEPAGE_EUC_KR),
             (uint8_t)SESSION_CODEPAGE_CP949 + 1U);
    CHECK_EQ(session_codepage_room_id(SESSION_CODEPAGE_JOHAB),
             (uint8_t)SESSION_CODEPAGE_CP949 + 1U);
    CHECK_EQ(session_codepage_room_id(SESSION_CODEPAGE_EUC_JP),
             (uint8_t)SESSION_CODEPAGE_CP932 + 1U);
    CHECK_EQ(session_codepage_room_id(SESSION_CODEPAGE_GB18030),
             (uint8_t)SESSION_CODEPAGE_CP936 + 1U);
    CHECK_EQ(session_codepage_room_id(SESSION_CODEPAGE_CP950),
             (uint8_t)SESSION_CODEPAGE_CP936 + 1U);
    for (int cp = SESSION_CODEPAGE_UTF8; cp < SESSION_CODEPAGE_COUNT; ++cp) {
        CHECK(session_codepage_room_id((session_codepage_t)cp) <=
              CHAT_ROOM_MAX_ID);
    }
}

TEST(language_defaults)
{
    CHECK_EQ(session_codepage_for_language(SESSION_UI_LANGUAGE_KO),
             SESSION_CODEPAGE_CP949);
    CHECK_EQ(session_codepage_for_language(SESSION_UI_LANGUAGE_JP),
             SESSION_CODEPAGE_CP932);
    CHECK_EQ(session_codepage_for_language(SESSION_UI_LANGUAGE_ZH),
             SESSION_CODEPAGE_CP936);
    CHECK_EQ(session_codepage_for_language(SESSION_UI_LANGUAGE_RU),
             SESSION_CODEPAGE_CP1251);
    CHECK_EQ(session_codepage_for_language(SESSION_UI_LANGUAGE_PL),
             SESSION_CODEPAGE_CP852);
    CHECK_EQ(session_codepage_for_language(SESSION_UI_LANGUAGE_EN),
             SESSION_CODEPAGE_CP437);
    CHECK_EQ(session_codepage_for_language(-1), SESSION_CODEPAGE_CP437);

    CHECK_EQ(session_codepage_language(SESSION_CODEPAGE_EUC_KR),
             SESSION_UI_LANGUAGE_KO);
    CHECK_EQ(session_codepage_language(SESSION_CODEPAGE_JOHAB),
             SESSION_UI_LANGUAGE_KO);
    CHECK_EQ(session_codepage_language(SESSION_CODEPAGE_EUC_JP),
             SESSION_UI_LANGUAGE_JP);
    CHECK_EQ(session_codepage_language(SESSION_CODEPAGE_GB18030),
             SESSION_UI_LANGUAGE_ZH);
    CHECK_EQ(session_codepage_language(SESSION_CODEPAGE_CP950),
             SESSION_UI_LANGUAGE_ZH);
}

TEST(ascii_passes_through_every_codepage)
{
    char out[64];
    for (int cp = SESSION_CODEPAGE_UTF8; cp < SESSION_CODEPAGE_AUTO; ++cp) {
        decode_bytes((session_codepage_t)cp, "Hi 42!", out, sizeof(out));
        CHECK_STR_EQ(out, "Hi 42!");
    }
}

TEST(cp437_single_byte_table)
{
    char out[64];
    /* 0x80 = Ç, 0xC9 = ╔, 0xDB = █ */
    decode_bytes(SESSION_CODEPAGE_CP437, "\x80\xC9\xDB", out, sizeof(out));
    CHECK_STR_EQ(out, "\xC3\x87\xE2\x95\x94\xE2\x96\x88");
}

TEST(cp1251_single_byte_table)
{
    char out[64];
    /* 0xC0 = А, 0xFF = я */
    decode_bytes(SESSION_CODEPAGE_CP1251, "\xC0\xFF", out, sizeof(out));
    CHECK_STR_EQ(out, "\xD0\x90\xD1\x8F");
}

TEST(cp949_lead_byte_waits_for_trail)
{
    session_codepage_context_t context = {0};
    char out[16];

    /* "가" is B0 A1 in CP949. */
    CHECK_EQ(session_codepage_byte_to_utf8(SESSION_CODEPAGE_CP949, &context,
                                           0xB0U, out, sizeof(out)),
             0);
    CHECK_EQ(context.state, 1);
    size_t n = session_codepage_byte_to_utf8(SESSION_CODEPAGE_CP949, &context,
                                             0xA1U, out, sizeof(out));
    CHECK_EQ(n, 3);
    CHECK_MEM_EQ(out, "\xEA\xB0\x80", 3U);
    CHECK_EQ(context.state, 0);
}

TEST(cp949_and_euc_kr_and_johab_decode)
{
    char out[128];
    /* "한글 ok" in CP949 and strict EUC-KR */
    decode_bytes(SESSION_CODEPAGE_CP949, "\xC7\xD1\xB1\xDB ok", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "\xED\x95\x9C\xEA\xB8\x80 ok");
    decode_bytes(SESSION_CODEPAGE_EUC_KR, "\xC7\xD1\xB1\xDB ok", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "\xED\x95\x9C\xEA\xB8\x80 ok");

    /* CP949 extended UHC syllables ("똠방각하 뷁"), including ASCII trail 0x63. */
    decode_bytes(SESSION_CODEPAGE_CP949,
                 "\x8C\x63\xB9\xE6\xB0\xA2\xC7\xCF \x94\xEE", out, sizeof(out));
    CHECK_STR_EQ(out, "똠방각하 뷁");

    /* Strict EUC-KR rejects CP949-only lead 0x8C while keeping ASCII 'c' intact. */
    decode_bytes(SESSION_CODEPAGE_EUC_KR, "\x8C" "c\xC7\xD1", out, sizeof(out));
    CHECK_STR_EQ(out, "?c한");

    /* JOHAB ("한글 뷁") */
    decode_bytes(SESSION_CODEPAGE_JOHAB, "\xD0\x65\x8B\x69 \xA6\xCA", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "한글 뷁");
}

TEST(cp932_and_euc_jp_decode)
{
    char out[128];
    /* "あい ｱｲｳ" in CP932 (Shift-JIS + single-byte half-width katakana) */
    decode_bytes(SESSION_CODEPAGE_CP932, "\x82\xA0\x82\xA2 \xB1\xB2\xB3", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "あい ｱｲｳ");

    /* EUC-JP 2-byte JIS X 0208 + 2-byte SS2 half-width katakana + 3-byte SS3 */
    decode_bytes(SESSION_CODEPAGE_EUC_JP,
                 "\xC6\xFC\xCB\xDC\xB8\xEC \x8E\xB1\x8E\xB2 \x8F\xB0\xA1", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "日本語 ｱｲ 丂");

    /* EUC-JP SS3 lossless recovery: 0x8F followed by valid 2-byte "あ" (0xA4 0xA2)
     * when {0x8F, 0xA4, 0xA2} is not assigned in JIS X 0212 still recovers "あ". */
    decode_bytes(SESSION_CODEPAGE_EUC_JP, "\x8F\xA4\xA2", out, sizeof(out));
    CHECK_STR_EQ(out, "?あ");
}

TEST(cp936_gb18030_and_cp950_decode)
{
    char out[128];
    /* CP936 (GBK): "中文" + single-byte 0x80 Euro sign */
    decode_bytes(SESSION_CODEPAGE_CP936, "\xD6\xD0\xCE\xC4 \x80", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "中文 €");

    /* GB18030: 4-byte "𠀀" (95 32 82 36) + 2-byte "测试" */
    decode_bytes(SESSION_CODEPAGE_GB18030,
                 "\x95\x32\x82\x36\xB2\xE2\xCA\xD4", out, sizeof(out));
    CHECK_STR_EQ(out, "𠀀测试");

    /* GB18030 aborted 4-byte sequence recovers ASCII digit and trailing char. */
    decode_bytes(SESSION_CODEPAGE_GB18030, "\x81" "0A", out, sizeof(out));
    CHECK_STR_EQ(out, "?0A");

    /* CP950 (Big5): "繁體中文 臺灣" (includes ASCII trail bytes 0x63, 0x4F, 0x57) */
    decode_bytes(SESSION_CODEPAGE_CP950,
                 "\xC1\x63\xC5\xE9\xA4\xA4\xA4\xE5 \xBB\x4F\xC6\x57", out,
                 sizeof(out));
    CHECK_STR_EQ(out, "繁體中文 臺灣");
}

TEST(invalid_dbcs_pair_is_replaced_not_dropped)
{
    char out[64];
    /*
     * Lead byte followed by a digit: 0x30 is not a CP949 trail byte, so the
     * pair is replaced with '?' and the digit is still decoded.
     */
    decode_bytes(SESSION_CODEPAGE_CP949, "\xB0" "0", out, sizeof(out));
    CHECK_STR_EQ(out, "?0");

    /* Invalid lead 0xC9 followed by valid CP949 "가" (0xB0 0xA1) recovers "가". */
    decode_bytes(SESSION_CODEPAGE_CP949, "\xC9\xB0\xA1", out, sizeof(out));
    CHECK_STR_EQ(out, "?가");
}

TEST(buffer_round_trips_and_error_recovery)
{
    const char *utf8_kr = "한글 뷁 똠방각하";
    char legacy[128];
    char back[128];

    size_t n = session_utf8_to_codepage(SESSION_CODEPAGE_CP949, utf8_kr,
                                        strlen(utf8_kr), legacy, sizeof(legacy));
    CHECK(n > 0U);
    size_t m = session_codepage_to_utf8(SESSION_CODEPAGE_CP949,
                                        (const unsigned char *)legacy, n, back,
                                        sizeof(back) - 1U);
    back[m] = '\0';
    CHECK_STR_EQ(back, utf8_kr);

    /* Round-trip every East Asian codepage. */
    const struct {
        session_codepage_t cp;
        const char *text;
    } cases[] = {
        {SESSION_CODEPAGE_EUC_KR, "한글 테스트"},
        {SESSION_CODEPAGE_JOHAB, "한글 뷁 똠방각하"},
        {SESSION_CODEPAGE_CP932, "日本語 アイウ ｱｲｳ"},
        {SESSION_CODEPAGE_EUC_JP, "日本語 ｱｲｳ 丂"},
        {SESSION_CODEPAGE_CP936, "简体中文测试"},
        {SESSION_CODEPAGE_GB18030, "𠀀测试中文"},
        {SESSION_CODEPAGE_CP950, "繁體中文 臺灣BBS"},
    };
    for (size_t idx = 0U; idx < sizeof(cases) / sizeof(cases[0]); ++idx) {
        size_t enc_len = session_utf8_to_codepage(
            cases[idx].cp, cases[idx].text, strlen(cases[idx].text), legacy,
            sizeof(legacy));
        CHECK(enc_len > 0U);
        size_t dec_len = session_codepage_to_utf8(
            cases[idx].cp, (const unsigned char *)legacy, enc_len, back,
            sizeof(back) - 1U);
        back[dec_len] = '\0';
        CHECK_STR_EQ(back, cases[idx].text);
    }

    /* Embedded invalid byte in CP949 buffer becomes '?' without truncating tail. */
    const unsigned char broken_cp949[] = {0xC7, 0xD1, 0xFF, 0xB1, 0xDB};
    m = session_codepage_to_utf8(SESSION_CODEPAGE_CP949, broken_cp949,
                                 sizeof(broken_cp949), back, sizeof(back) - 1U);
    back[m] = '\0';
    CHECK_STR_EQ(back, "한?글");

    /* Unmappable 4-byte UTF-8 emoji does not abort UTF-8 -> CP949 conversion. */
    const char *with_emoji = "한글 🚀 테스트";
    n = session_utf8_to_codepage(SESSION_CODEPAGE_CP949, with_emoji,
                                 strlen(with_emoji), legacy, sizeof(legacy));
    CHECK(n > 0U);
    m = session_codepage_to_utf8(SESSION_CODEPAGE_CP949,
                                 (const unsigned char *)legacy, n, back,
                                 sizeof(back) - 1U);
    back[m] = '\0';
    CHECK(strncmp(back, "한글 ", strlen("한글 ")) == 0);
    CHECK(strstr(back, " 테스트") != NULL);
}

TEST(chunked_utf8_to_codepage_matches_full)
{
    const char *utf8 = "한글 뷁 똠방각하 테스트 🚀 끝";
    char full[128];
    size_t full_len = session_utf8_to_codepage(
        SESSION_CODEPAGE_CP949, utf8, strlen(utf8), full, sizeof(full));
    CHECK(full_len > 0U);

    /* Convert via tiny 5-byte chunks and confirm byte-for-byte equivalence. */
    char stitched[128];
    size_t stitched_len = 0U;
    size_t offset = 0U;
    const size_t total_in = strlen(utf8);
    while (offset < total_in) {
        char tiny[5];
        size_t consumed = 0U;
        size_t produced = session_utf8_to_codepage_chunk(
            SESSION_CODEPAGE_CP949, utf8 + offset, total_in - offset,
            &consumed, tiny, sizeof(tiny));
        CHECK(consumed > 0U);
        CHECK(stitched_len + produced <= sizeof(stitched));
        memcpy(stitched + stitched_len, tiny, produced);
        stitched_len += produced;
        offset += consumed;
    }
    CHECK_EQ(stitched_len, full_len);
    CHECK_MEM_EQ(stitched, full, full_len);
}

TEST(utf8_to_utf8_is_a_copy)
{
    char out[8];
    size_t n = session_utf8_to_codepage(SESSION_CODEPAGE_UTF8, "abc", 3U, out,
                                        sizeof(out));
    CHECK_EQ(n, 3);
    CHECK_MEM_EQ(out, "abc", 3U);
    CHECK_EQ(session_utf8_to_codepage(SESSION_CODEPAGE_UTF8, "abc", 0U, out,
                                      sizeof(out)),
             0);
}

TEST(auto_detect)
{
    const unsigned char utf8[] = "\xED\x95\x9C\xEA\xB8\x80 hi";
    const unsigned char ascii[] = "hello";

    CHECK_EQ(session_codepage_detect_auto(utf8, sizeof(utf8) - 1U),
             SESSION_CODEPAGE_UTF8);
    CHECK_EQ(session_codepage_detect_auto(ascii, sizeof(ascii) - 1U),
             SESSION_CODEPAGE_UTF8);
    CHECK_EQ(session_codepage_detect_auto(NULL, 0U), SESSION_CODEPAGE_UTF8);
#ifndef SSH_CHATTER_HAVE_UCHARDET
    /* Shift-JIS "ア" (0x83 0x41) */
    const unsigned char sjis[] = {0x83, 0x41};
    CHECK_EQ(session_codepage_detect_auto(sjis, sizeof(sjis)),
             SESSION_CODEPAGE_CP932);
#else
    /* With uchardet, EUC-JP must map to EUC-JP rather than Shift-JIS (CP932). */
    const unsigned char euc_jp_long[] =
        "\xA4\xB3\xA4\xF3\xA4\xCB\xA4\xC1\xA4\xCF\xA1\xA2\xC6\xFC\xCB\xDC"
        "\xB8\xEC\xA4\xCE\xA5\xC6\xA5\xB9\xA5\xC8\xA4\xC7\xA4\xB9\xA1\xA3";
    CHECK_EQ(session_codepage_detect_auto(euc_jp_long, sizeof(euc_jp_long) - 1U),
             SESSION_CODEPAGE_EUC_JP);
#endif
}

/*
 * Regression: East Asian heuristic auto-detection across Korean (EUC-KR,
 * CP949 extended, Jamo, Hanja, 0xC0/0xC1 lead bytes), Japanese (Shift-JIS,
 * half-width katakana, EUC-JP), Simplified Chinese (GBK, GB18030 4-byte),
 * and Traditional Chinese (Big5/CP950).
 */
TEST(auto_detect_east_asian_heuristics)
{
#ifndef SSH_CHATTER_HAVE_UCHARDET
    /* "한글 테스트" in CP949/EUC-KR */
    const unsigned char korean[] = {0xC7, 0xD1, 0xB1, 0xDB, ' ', 0xC5,
                                    0xD7, 0xBD, 0xBA, 0xC6, 0xAE};
    /* "안녕ㅋㅋ" in CP949 (Hangul + Jamo 0xA4 0xBB) */
    const unsigned char korean_jamo[] = {0xBE, 0xC8, 0xB3, 0xE7,
                                         0xA4, 0xBB, 0xA4, 0xBB};
    /* "똠방각하" in CP949 (extended UHC 0x8C 0x63 + EUC-KR Hangul) */
    const unsigned char korean_uhc[] = {0x8C, 0x63, 0xB9, 0xE6,
                                        0xB0, 0xA2, 0xC7, 0xCF};
    /* "한국어(韓國語)" in CP949/EUC-KR (Hangul + Hanja including 0xF9) */
    const unsigned char korean_hanja[] = {0xC7, 0xD1, 0xB1, 0xB9, 0xBE, 0xEE,
                                          '(',  0xF9, 0xDB, 0xCF, 0xD0, 0xE5,
                                          0xDE, ')'};
    /* "유정" (0xC0 0xAF 0xC1 0xA4): overlong UTF-8 lookalike, must be CP949. */
    const unsigned char korean_c0[] = {0xC0, 0xAF, 0xC1, 0xA4};
    /* "中文" and "中国" in GBK */
    const unsigned char chinese[] = {0xD6, 0xD0, 0xCE, 0xC4};
    const unsigned char mixed_cn[] = {0xD6, 0xD0, 0xB9, 0xFA};
    /* "𠀀测试" in GB18030 (4-byte + 2-byte) */
    const unsigned char gb18030[] = {0x95, 0x32, 0x82, 0x36,
                                     0xB2, 0xE2, 0xCA, 0xD4};
    /* "繁體中文" and "臺灣BBS" in Big5/CP950 */
    const unsigned char big5_a[] = {0xC1, 0x63, 0xC5, 0xE9,
                                    0xA4, 0xA4, 0xA4, 0xE5};
    const unsigned char big5_b[] = {0xBB, 0x4F, 0xC6, 0x57, 'B', 'B', 'S'};
    /* "あい日本" and "ｱｲｳ" in Shift-JIS/CP932 */
    const unsigned char sjis[] = {0x82, 0xA0, 0x82, 0xA2,
                                  0x93, 0xFA, 0x96, 0x7B};
    const unsigned char sjis_halfk[] = {0xB1, 0xB2, 0xB3};
    /* "こんにちは" and "日本語ｱｲｳ" in EUC-JP */
    const unsigned char euc_jp[] = {0xA4, 0xB3, 0xA4, 0xF3, 0xA4,
                                    0xCB, 0xA4, 0xC1, 0xA4, 0xCF};
    const unsigned char euc_jp_ss2[] = {0xC6, 0xFC, 0xCB, 0xDC, 0xB8, 0xEC,
                                        0x8E, 0xB1, 0x8E, 0xB2, 0x8E, 0xB3};
    /* Lone trailing lead byte is ignored rather than misread. */
    const unsigned char truncated[] = {'o', 'k', 0xC7};

    CHECK_EQ(session_codepage_detect_auto(korean, sizeof(korean)),
             SESSION_CODEPAGE_CP949);
    CHECK_EQ(session_codepage_detect_auto(korean_jamo, sizeof(korean_jamo)),
             SESSION_CODEPAGE_CP949);
    CHECK_EQ(session_codepage_detect_auto(korean_uhc, sizeof(korean_uhc)),
             SESSION_CODEPAGE_CP949);
    CHECK_EQ(session_codepage_detect_auto(korean_hanja, sizeof(korean_hanja)),
             SESSION_CODEPAGE_CP949);
    CHECK_EQ(session_codepage_detect_auto(korean_c0, sizeof(korean_c0)),
             SESSION_CODEPAGE_CP949);
    CHECK_EQ(session_codepage_detect_auto(chinese, sizeof(chinese)),
             SESSION_CODEPAGE_CP936);
    CHECK_EQ(session_codepage_detect_auto(mixed_cn, sizeof(mixed_cn)),
             SESSION_CODEPAGE_CP936);
    CHECK_EQ(session_codepage_detect_auto(gb18030, sizeof(gb18030)),
             SESSION_CODEPAGE_GB18030);
    CHECK_EQ(session_codepage_detect_auto(big5_a, sizeof(big5_a)),
             SESSION_CODEPAGE_CP950);
    CHECK_EQ(session_codepage_detect_auto(big5_b, sizeof(big5_b)),
             SESSION_CODEPAGE_CP950);
    CHECK_EQ(session_codepage_detect_auto(sjis, sizeof(sjis)),
             SESSION_CODEPAGE_CP932);
    CHECK_EQ(session_codepage_detect_auto(sjis_halfk, sizeof(sjis_halfk)),
             SESSION_CODEPAGE_CP932);
    CHECK_EQ(session_codepage_detect_auto(euc_jp, sizeof(euc_jp)),
             SESSION_CODEPAGE_EUC_JP);
    CHECK_EQ(session_codepage_detect_auto(euc_jp_ss2, sizeof(euc_jp_ss2)),
             SESSION_CODEPAGE_EUC_JP);
    CHECK_EQ(session_codepage_detect_auto(truncated, sizeof(truncated)),
             SESSION_CODEPAGE_UTF8);
#endif
}

TEST(stream_auto_detect_waits_for_complete_character)
{
    bool incomplete = false;

    /* 1-byte CP949 lead must stay pending instead of prematurely picking UTF-8. */
    const unsigned char cp949_lead[] = {0xC7};
    CHECK_EQ(session_codepage_detect_stream(cp949_lead, 1U, &incomplete),
             SESSION_CODEPAGE_AUTO);
    CHECK(incomplete);

    /* 2-byte CP949 "한" (0xC7 0xD1) resolves cleanly to CP949. */
#ifndef SSH_CHATTER_HAVE_UCHARDET
    const unsigned char cp949_char[] = {0xC7, 0xD1};
    CHECK_EQ(session_codepage_detect_stream(cp949_char, 2U, &incomplete),
             SESSION_CODEPAGE_CP949);
    CHECK(!incomplete);
#endif

    /* 1- and 2-byte prefixes of UTF-8 "한" (\xED\x95\x9C) stay pending. */
    const unsigned char utf8_han[] = {0xED, 0x95, 0x9C};
    CHECK_EQ(session_codepage_detect_stream(utf8_han, 1U, &incomplete),
             SESSION_CODEPAGE_AUTO);
    CHECK(incomplete);
    CHECK_EQ(session_codepage_detect_stream(utf8_han, 2U, &incomplete),
             SESSION_CODEPAGE_AUTO);
    CHECK(incomplete);
    CHECK_EQ(session_codepage_detect_stream(utf8_han, 3U, &incomplete),
             SESSION_CODEPAGE_UTF8);
    CHECK(!incomplete);

    /* 4-byte GB18030 prefix stays pending until the 4th byte arrives. */
    const unsigned char gb4[] = {0x95, 0x32, 0x82, 0x36};
    CHECK_EQ(session_codepage_detect_stream(gb4, 2U, &incomplete),
             SESSION_CODEPAGE_AUTO);
    CHECK(incomplete);
    CHECK_EQ(session_codepage_detect_stream(gb4, 3U, &incomplete),
             SESSION_CODEPAGE_AUTO);
    CHECK(incomplete);
    CHECK_EQ(session_codepage_detect_stream(gb4, 4U, &incomplete),
             SESSION_CODEPAGE_GB18030);
    CHECK(!incomplete);
}

TEST(codepage_review_regressions)
{
    /* big5-hkscs is not aliased to plain CP950. */
    session_codepage_t parsed = SESSION_CODEPAGE_UTF8;
    CHECK(!session_codepage_from_name("big5-hkscs", &parsed));

    /* Full-buffer EUC-KR/EUC-JP/CP950 must reject C1 pass-through like the
     * byte-wise decoder. */
    char out[64];
    const unsigned char euckr_c1[] = {0x8C, 0x63, 0xC7, 0xD1};
    size_t n = session_codepage_to_utf8(SESSION_CODEPAGE_EUC_KR, euckr_c1,
                                        sizeof(euckr_c1), out, sizeof(out));
    out[n] = '\0';
    CHECK_STR_EQ(out, "?c한");

    const unsigned char euckr_lead_then_c1[] = {0xC7, 0x8C, 0x63, 0xC7, 0xD1};
    n = session_codepage_to_utf8(SESSION_CODEPAGE_EUC_KR, euckr_lead_then_c1,
                                 sizeof(euckr_lead_then_c1), out, sizeof(out));
    out[n] = '\0';
    CHECK_STR_EQ(out, "??c한");

    const unsigned char eucjp_c1[] = {0x80, 0xC6, 0xFC};
    n = session_codepage_to_utf8(SESSION_CODEPAGE_EUC_JP, eucjp_c1,
                                 sizeof(eucjp_c1), out, sizeof(out));
    out[n] = '\0';
    CHECK_STR_EQ(out, "?日");

    const unsigned char cp950_c1[] = {0x80, 0xA4, 0xA4};
    n = session_codepage_to_utf8(SESSION_CODEPAGE_CP950, cp950_c1,
                                 sizeof(cp950_c1), out, sizeof(out));
    out[n] = '\0';
    CHECK_STR_EQ(out, "?中");

    /* Chunk UTF-8 fast path must return 0 when capacity cannot hold 1st glyph. */
    const char *eacute = "\xC3\xA9";
    size_t consumed = 99U;
    n = session_utf8_to_codepage_chunk(SESSION_CODEPAGE_UTF8, eacute, 2U,
                                       &consumed, out, 1U);
    CHECK_EQ(n, 0U);
    CHECK_EQ(consumed, 0U);
    n = session_utf8_to_codepage_chunk(SESSION_CODEPAGE_UTF8, eacute, 2U,
                                       &consumed, out, 2U);
    CHECK_EQ(n, 2U);
    CHECK_EQ(consumed, 2U);
    CHECK_MEM_EQ(out, eacute, 2U);

    /* Streaming CP936 preserves 0x80 Euro AND decodes 4-byte GB18030 quads,
     * while recovering identically on non-GB18030 bytes. */
    const unsigned char gbk_gb18030_mix[] = {
        0xD6, 0xD0, 0x80, 0x95, 0x32, 0x82, 0x36, 0x95, 0x32, 'A'};
    session_codepage_context_t ctx = {0};
    char stream_out[64];
    size_t stream_len = 0U;
    for (size_t idx = 0U; idx < sizeof(gbk_gb18030_mix); ++idx) {
        char piece[16];
        size_t got = session_codepage_byte_to_utf8(
            SESSION_CODEPAGE_CP936, &ctx, gbk_gb18030_mix[idx], piece,
            sizeof(piece));
        if (got > 0U) {
            memcpy(stream_out + stream_len, piece, got);
            stream_len += got;
        }
    }
    stream_out[stream_len] = '\0';
    CHECK_STR_EQ(stream_out, "中€𠀀?2A");

    /* Unrecognized Latin-1 text must not double-free uchardet when enabled. */
    const unsigned char latin1[] =
        "caf\xE9 r\xE9sum\xE9 na\xEFve \xFC" "ber gar\xE7on cr\xE8me br\xFBl\xE9" "e";
    (void)session_codepage_detect_auto(latin1, sizeof(latin1) - 1U);
}

int main(void)
{
    RUN_TEST(codepage_names_and_aliases);
    RUN_TEST(iconv_names_and_room_mapping);
    RUN_TEST(language_defaults);
    RUN_TEST(ascii_passes_through_every_codepage);
    RUN_TEST(cp437_single_byte_table);
    RUN_TEST(cp1251_single_byte_table);
    RUN_TEST(cp949_lead_byte_waits_for_trail);
    RUN_TEST(cp949_and_euc_kr_and_johab_decode);
    RUN_TEST(cp932_and_euc_jp_decode);
    RUN_TEST(cp936_gb18030_and_cp950_decode);
    RUN_TEST(invalid_dbcs_pair_is_replaced_not_dropped);
    RUN_TEST(buffer_round_trips_and_error_recovery);
    RUN_TEST(chunked_utf8_to_codepage_matches_full);
    RUN_TEST(utf8_to_utf8_is_a_copy);
    RUN_TEST(auto_detect);
    RUN_TEST(auto_detect_east_asian_heuristics);
    RUN_TEST(stream_auto_detect_waits_for_complete_character);
    RUN_TEST(codepage_review_regressions);
    return TEST_REPORT();
}
