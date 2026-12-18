#include "../../src/host_aggregate.c"

#include <sys/socket.h>
#include <unistd.h>

#include "test_harness.h"

static char g_dir[PATH_MAX];

static host_t *new_host(void)
{
    host_t *host = calloc(1U, sizeof(*host));
    if (host != NULL) {
        ttak_mutex_init(&host->lock);
        ttak_mutex_init(&host->user_data_lock);
        host->user_data_lock_initialized = true;
        chat_room_init(&host->room);
        snprintf(host->user_data_root, sizeof(host->user_data_root), "%s",
                 g_dir);
        snprintf(host->state_file_path, sizeof(host->state_file_path),
                 "%s/multilingual-state.dat", g_dir);
        host->next_message_id = 1U;
        host_preferences_ensure(host);
        host_operator_grants_ensure(host);
    }
    return host;
}

static void free_host(host_t *host)
{
    if (host != NULL) {
        sshc_gc_free(host->history);
        sshc_gc_free(host->preferences);
        sshc_gc_free(host->operator_grants);
        sshc_gc_free(host->replies);
        ttak_mutex_destroy(&host->room.lock);
        ttak_mutex_destroy(&host->user_data_lock);
        ttak_mutex_destroy(&host->lock);
        free(host);
    }
}

static session_ctx_t new_session(host_t *host)
{
    session_ctx_t ctx = {0};
    ctx.owner = host;
    snprintf(ctx.user.name, sizeof(ctx.user.name), "%s", "tester");
    return ctx;
}

typedef struct command_output_reader {
    int fd;
    char *output;
    size_t cap;
    size_t used;
} command_output_reader_t;

static void *command_output_drain(void *argument)
{
    command_output_reader_t *reader = argument;
    char discard[4096];
    for (;;) {
        const bool keep = reader->used + 1U < reader->cap;
        void *destination = keep ? reader->output + reader->used : discard;
        const size_t available = keep ? reader->cap - reader->used - 1U
                                      : sizeof(discard);
        ssize_t n = read(reader->fd, destination, available);
        if (n > 0) {
            if (keep) {
                reader->used += (size_t)n;
            }
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    return NULL;
}

static bool command_output(session_ctx_t *ctx, const char *command, char *output,
                           size_t cap)
{
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        return false;
    }
    command_output_reader_t reader = {
        .fd = fds[0], .output = output, .cap = cap, .used = 0U};
    pthread_t thread;
    if (pthread_create(&thread, NULL, command_output_drain, &reader) != 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    ctx->transport_kind = SESSION_TRANSPORT_TELNET;
    ctx->telnet_fd = fds[1];
    session_dispatch_command(ctx, command);
    close(fds[1]);
    pthread_join(thread, NULL);
    close(fds[0]);
    output[reader.used] = '\0';
    return true;
}

TEST(routes_utf8_and_legacy_codepages_but_keeps_ascii_and_cp437)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    session_ctx_t ctx = new_session(host);
    ctx.multilingual_route_enabled = true;

    chat_history_entry_t stored = {0};
    CHECK(host_history_record_user(host, &ctx, "hi", false, &stored));
    CHECK_EQ(stored.room_id, CHAT_ROOM_MAIN);
    CHECK(host_history_record_user(host, &ctx, "안녕하세요", false, &stored));
    CHECK_EQ(stored.room_id, CHAT_ROOM_UTF8);

    ctx.cp437_input_enabled = true;
    ctx.active_codepage = SESSION_CODEPAGE_CP949;
    CHECK(host_history_record_user(host, &ctx, "안녕하세요", false, &stored));
    CHECK_EQ(stored.room_id, (uint8_t)SESSION_CODEPAGE_CP949 + 1U);

    ctx.active_codepage = SESSION_CODEPAGE_CP437;
    CHECK(host_history_record_user(host, &ctx, "£", false, &stored));
    CHECK_EQ(stored.room_id, CHAT_ROOM_MAIN);

    ctx.multilingual_route_enabled = false;
    ctx.active_codepage = SESSION_CODEPAGE_CP949;
    CHECK(host_history_record_user(host, &ctx, "안녕하세요", false, &stored));
    CHECK_EQ(stored.room_id, CHAT_ROOM_MAIN);
    ctx.multilingual_route_override = CHAT_ROOM_UTF8;
    ctx.multilingual_route_override_active = true;
    CHECK(host_history_record_user(host, &ctx, "hi", false, &stored));
    CHECK_EQ(stored.room_id, CHAT_ROOM_UTF8);
    ctx.multilingual_route_override_active = false;

    CHECK(session_chat_room_exists(host, CHAT_ROOM_UTF8));
    CHECK(session_chat_room_exists(host, (uint8_t)SESSION_CODEPAGE_CP949 + 1U));
    CHECK(!session_chat_room_exists(host, CHAT_ROOM_CP437));
    free_host(host);
}

TEST(room_history_and_route_preference_survive_reload)
{
    host_t *writer = new_host();
    CHECK(writer != NULL);
    unlink(writer->state_file_path);
    session_ctx_t ctx = new_session(writer);
    ctx.multilingual_route_enabled = true;
    host_store_multilingual_route(writer, &ctx);

    chat_history_entry_t stored = {0};
    CHECK(host_history_record_user(writer, &ctx, "안녕하세요", false, &stored));
    CHECK_EQ(stored.room_id, CHAT_ROOM_UTF8);
    CHECK_EQ(writer->history[0].room_id, CHAT_ROOM_UTF8);
    ttak_mutex_lock(&writer->lock);
    host_state_save_force_locked(writer);
    ttak_mutex_unlock(&writer->lock);

    FILE *fp = fopen(writer->state_file_path, "rb");
    CHECK(fp != NULL);
    CHECK_EQ(fseek(fp, (long)sizeof(host_state_header_t), SEEK_SET), 0);
    host_state_history_entry_t serialized = {0};
    CHECK_EQ(fread(&serialized, sizeof(serialized), 1U, fp), 1U);
    fclose(fp);
    CHECK_EQ(serialized.reserved[1], CHAT_ROOM_UTF8);

    host_t *reader = new_host();
    CHECK(reader != NULL);
    host_state_load(reader);
    CHECK_EQ(reader->history_count, 1U);
    CHECK_EQ(reader->history[0].room_id, CHAT_ROOM_UTF8);
    CHECK(session_chat_room_exists(reader, CHAT_ROOM_UTF8));
    ttak_mutex_lock(&reader->lock);
    user_preference_t *pref = host_find_preference_locked(reader, "tester", "");
    CHECK(pref != NULL);
    CHECK(pref->multilingual_route_enabled);
    ttak_mutex_unlock(&reader->lock);
    free_host(writer);
    free_host(reader);
}

TEST(room_visibility_and_navigation_follow_created_rooms)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    session_ctx_t sender = new_session(host);
    snprintf(sender.user.name, sizeof(sender.user.name), "%s", "alice");
    sender.multilingual_route_enabled = true;
    chat_history_entry_t stored = {0};
    CHECK(host_history_record_user(host, &sender, "안녕하세요", false, &stored));

    session_ctx_t ctx = new_session(host);
    CHECK(session_should_hide_entry(&ctx, &stored));
    atomic_store(&ctx.current_room, CHAT_ROOM_UTF8);
    CHECK(!session_should_hide_entry(&ctx, &stored));
    atomic_store(&ctx.current_room, CHAT_ROOM_MAIN);

    char output[16384];
    CHECK(command_output(&ctx, "/room list", output, sizeof(output)));
    CHECK(strstr(output, "Available rooms:") != NULL);
    CHECK(strstr(output, "main") != NULL);
    CHECK(strstr(output, "UTF-8") != NULL);
    CHECK(command_output(&ctx, "/room join CP949", output, sizeof(output)));
    CHECK(strstr(output, "Room 'CP949' was not found.") != NULL);
    CHECK(command_output(&ctx, "/room join UTF-8", output, sizeof(output)));
    CHECK_EQ(atomic_load(&ctx.current_room), CHAT_ROOM_UTF8);
    CHECK(strstr(output, "Joined room UTF-8.") != NULL);
    CHECK(strstr(output, "1 unread messages in UTF-8.") != NULL);
    CHECK(command_output(&ctx, "/room", output, sizeof(output)));
    CHECK(strstr(output, "Current room: UTF-8") != NULL);

    CHECK(command_output(&ctx, "/multilingual-route on", output,
                         sizeof(output)));
    CHECK(ctx.multilingual_route_enabled);
    user_preference_t *pref = host_find_preference_locked(host, "tester", "");
    CHECK(pref != NULL);
    CHECK(pref->multilingual_route_enabled);
    CHECK(command_output(&ctx, "/multilingual-route off", output,
                         sizeof(output)));
    CHECK(!ctx.multilingual_route_enabled);
    CHECK(!pref->multilingual_route_enabled);
    free_host(host);
}

TEST(unread_room_tracks_read_cursor_and_room_activity)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    unlink(host->state_file_path);
    session_ctx_t sender = new_session(host);
    snprintf(sender.user.name, sizeof(sender.user.name), "%s", "alice");
    sender.multilingual_route_enabled = true;
    session_ctx_t ctx = new_session(host);
    snprintf(ctx.user.name, sizeof(ctx.user.name), "%s", "reader");

    chat_history_entry_t stored = {0};
    CHECK(host_history_record_user(host, &sender, "hello", false, &stored));
    CHECK(host_history_record_user(host, &sender, "안녕하세요", false, &stored));
    CHECK(host_history_record_user(host, &sender, "reader ping", false, &stored));
    CHECK(host_history_record_user(host, &ctx, "own", false, &stored));
    CHECK(session_user_data_load(&ctx));
    CHECK_EQ(session_unread_current_count(&ctx), 2U);

    char output[65536];
    CHECK(command_output(&ctx, "/room list", output, sizeof(output)));
    CHECK(strstr(output, "* main") != NULL);
    CHECK(strstr(output, "users:") != NULL);
    CHECK(strstr(output, "unread:") != NULL);
    CHECK(strstr(output, "last:") != NULL);
    CHECK(strstr(output, "UTF-8") != NULL);

    CHECK(command_output(&ctx, "/unread", output, sizeof(output)));
    CHECK(strstr(output, "-- Unread messages in main (2) --") != NULL);
    CHECK(strstr(output, "hello") != NULL);
    CHECK(strstr(output, "reader ping") != NULL);
    CHECK(strstr(output, " own") == NULL);
    CHECK_EQ(ctx.user_data.room_read_message_ids[CHAT_ROOM_MAIN], 3U);

    user_data_record_t saved;
    CHECK(user_data_load(host->user_data_root, "reader", nullptr, &saved));
    CHECK_EQ(saved.room_read_message_ids[CHAT_ROOM_MAIN], 3U);
    CHECK(command_output(&ctx, "/unread", output, sizeof(output)));
    CHECK(strstr(output, "No unread messages in main.") != NULL);
    free_host(host);
}

TEST(unread_paging_only_advances_past_displayed_messages)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    unlink(host->state_file_path);
    session_ctx_t sender = new_session(host);
    snprintf(sender.user.name, sizeof(sender.user.name), "%s", "alice");
    session_ctx_t ctx = new_session(host);
    snprintf(ctx.user.name, sizeof(ctx.user.name), "%s", "pager");
    chat_history_entry_t stored = {0};
    for (size_t idx = 1U; idx <= 105U; ++idx) {
        char text[32];
        snprintf(text, sizeof(text), "msg%zu", idx);
        CHECK(host_history_record_user(host, &sender, text, false, &stored));
    }

    char output[131072];
    CHECK(command_output(&ctx, "/unread", output, sizeof(output)));
    CHECK(strstr(output, "Showing the oldest 100 messages.") != NULL);
    CHECK(strstr(output, "msg1") != NULL);
    CHECK(strstr(output, "msg100") != NULL);
    CHECK(strstr(output, "msg101") == NULL);
    CHECK_EQ(ctx.user_data.room_read_message_ids[CHAT_ROOM_MAIN], 100U);

    CHECK(command_output(&ctx, "/unread", output, sizeof(output)));
    CHECK(strstr(output, "-- Unread messages in main (5) --") != NULL);
    CHECK(strstr(output, "msg101") != NULL);
    CHECK(strstr(output, "msg105") != NULL);
    CHECK_EQ(ctx.user_data.room_read_message_ids[CHAT_ROOM_MAIN], stored.message_id);
    free_host(host);
}

TEST(unread_mentions_include_replies_and_private_messages)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    unlink(host->state_file_path);
    session_ctx_t ctx = new_session(host);
    snprintf(ctx.user.name, sizeof(ctx.user.name), "%s", "mention_reader");
    session_ctx_t sender = new_session(host);
    snprintf(sender.user.name, sizeof(sender.user.name), "%s", "alice");

    chat_history_entry_t parent = {0};
    CHECK(host_history_record_user(host, &ctx, "parent", false, &parent));
    chat_history_entry_t mention = {0};
    CHECK(host_history_record_user(host, &sender, "hello mention_reader", false,
                                   &mention));
    chat_reply_entry_t reply = {0};
    reply.parent_message_id = parent.message_id;
    reply.created_at = time(nullptr);
    snprintf(reply.username, sizeof(reply.username), "%s", "alice");
    snprintf(reply.message, sizeof(reply.message), "%s", "answer");
    chat_reply_entry_t stored_reply = {0};
    CHECK(host_replies_commit_entry(host, &reply, &stored_reply));
    session_unread_record_private(&ctx, "alice", "private hello");
    CHECK_EQ(ctx.user_data.unread_pm_count, 1U);

    char output[65536];
    CHECK(command_output(&ctx, "/unread mentions", output, sizeof(output)));
    CHECK(strstr(output, "Unread mentions:") != NULL);
    CHECK(strstr(output, "hello mention_reader") != NULL);
    CHECK(strstr(output, "Unread replies:") != NULL);
    CHECK(strstr(output, "answer") != NULL);
    CHECK(strstr(output, "Unread private messages:") != NULL);
    CHECK(strstr(output, "private hello") != NULL);
    CHECK_EQ(ctx.user_data.unread_pm_count, 0U);
    CHECK(ctx.user_data.mention_read_message_id >= mention.message_id);
    CHECK(ctx.user_data.reply_read_id >= stored_reply.reply_id);

    CHECK(command_output(&ctx, "/unread mentions", output, sizeof(output)));
    CHECK(strstr(output, "No unread mentions, replies, or private messages.") != NULL);
    free_host(host);
}

TEST(detailed_help_is_localized_and_searchable)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    session_ctx_t ctx = new_session(host);
    char output[32768];
    CHECK(command_output(&ctx, "/help reply", output, sizeof(output)));
    CHECK(strstr(output, "Usage: /reply") != NULL);
    CHECK(strstr(output, "Reply to a message or reply.") != NULL);
    CHECK(strstr(output, "Example: /reply 6428b Thanks!") != NULL);
    CHECK(strstr(output, "Related commands: thread, chat, unread") != NULL);

    ctx.ui_language = SESSION_UI_LANGUAGE_KO;
    CHECK(command_output(&ctx, "/help unread", output, sizeof(output)));
    CHECK(strstr(output, "사용법: /unread") != NULL);
    CHECK(strstr(output, "읽은 위치는 저장됩니다.") != NULL);
    CHECK(command_output(&ctx, "/help 답장", output, sizeof(output)));
    CHECK(strstr(output, "사용법: /답장") != NULL);
    CHECK(strstr(output, "메시지 또는 답글에 답장합니다.") != NULL);
    CHECK(command_output(&ctx, "/help missing", output, sizeof(output)));
    CHECK(strstr(output, "도움말이 없습니다") != NULL);
    CHECK(command_output(&ctx, "/help ban", output, sizeof(output)));
    CHECK(strstr(output, "도움말이 없습니다") != NULL);
    free_host(host);
}

TEST(update_command_migrates_records_and_requests_restart)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    host->user_data_ready = user_data_ensure_root(host->user_data_root);
    CHECK(host->user_data_ready);
    volatile sig_atomic_t shutdown_flag = 0;
    host->shutdown_flag = &shutdown_flag;

    user_data_record_t legacy;
    CHECK(user_data_init(&legacy, "legacy", NULL));
    legacy.version = 7U;
    char path[PATH_MAX];
    CHECK(user_data_path_for(host->user_data_root, "legacy", NULL, true, path,
                             sizeof(path)));
    FILE *fp = fopen(path, "wb");
    CHECK(fp != NULL);
    CHECK_EQ(fwrite(&legacy, offsetof(user_data_record_t, room_read_message_ids),
                    1U, fp),
             1U);
    fclose(fp);

    session_ctx_t ctx = new_session(host);
    char output[32768];
    CHECK(command_output(&ctx, "/update", output, sizeof(output)));
    CHECK(strstr(output, "Only operators may update server records.") != NULL);
    CHECK_EQ(shutdown_flag, 0);

    ctx.user.is_operator = true;
    ctx.ui_language = SESSION_UI_LANGUAGE_KO;
    CHECK(command_output(&ctx, "/help 업데이트", output, sizeof(output)));
    CHECK(strstr(output, "사용법: /업데이트") != NULL);
    CHECK(strstr(output, "모든 구식 사용자 레코드를") != NULL);
    CHECK(command_output(&ctx, "/업데이트", output, sizeof(output)));
    CHECK(strstr(output, "레코드 업데이트 완료: 변환 1개") != NULL);
    CHECK(strstr(output, "지금 서버를 재시작합니다.") != NULL);
    CHECK_EQ(shutdown_flag, 1);
    CHECK(host->force_restart_requested);

    user_data_record_t loaded;
    CHECK(user_data_load(host->user_data_root, "legacy", NULL, &loaded));
    CHECK_EQ(loaded.version, 8U);
    free_host(host);
}

/* Capture raw bytes written by session_channel_write / session_send_line /
 * session_local_echo_bytes over a real socketpair. */
static size_t capture_session_write(session_ctx_t *ctx,
                                    void (*fn)(session_ctx_t *, const void *),
                                    const void *arg, unsigned char *output,
                                    size_t cap)
{
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        return 0U;
    }
    command_output_reader_t reader = {
        .fd = fds[0], .output = (char *)output, .cap = cap, .used = 0U};
    pthread_t thread;
    if (pthread_create(&thread, NULL, command_output_drain, &reader) != 0) {
        close(fds[0]);
        close(fds[1]);
        return 0U;
    }
    ctx->transport_kind = SESSION_TRANSPORT_TELNET;
    ctx->telnet_fd = fds[1];
    fn(ctx, arg);
    close(fds[1]);
    pthread_join(thread, NULL);
    close(fds[0]);
    if (reader.used < cap) {
        output[reader.used] = '\0';
    }
    return reader.used;
}

static void emit_chat_line(session_ctx_t *ctx, const void *arg)
{
    session_send_line(ctx, (const char *)arg);
}

static void emit_raw_channel(session_ctx_t *ctx, const void *arg)
{
    const char *text = (const char *)arg;
    session_channel_write(ctx, text, strlen(text));
}

static void emit_echo_bytes(session_ctx_t *ctx, const void *arg)
{
    const char *text = (const char *)arg;
    session_local_echo_bytes(ctx, text, strlen(text));
}

TEST(retro_korean_and_asian_output_encodes_chat_and_preserves_prefix)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    session_ctx_t ctx = new_session(host);
    char out[4096];

    /* /retro on ko must disable hybrid bypass so chat lines render in CP949. */
    CHECK(command_output(&ctx, "/retro on ko", out, sizeof(out)));
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_CP949);
    CHECK(ctx.prefer_cp437_output);
    CHECK(ctx.cp437_input_enabled);
    CHECK(!ctx.hybrid_output_mode);

    unsigned char wire[4096];
    size_t wire_len = capture_session_write(&ctx, emit_chat_line,
                                            "한글 똠방각하 ↳ 테스트", wire,
                                            sizeof(wire));
    CHECK(wire_len > 0U);
    /* Expected CP949 bytes: "한글" = C7 D1 B1 DB, "똠" = 8C 63, "↳" -> "->" */
    const unsigned char cp949_hangeul[] = {0xC7, 0xD1, 0xB1, 0xDB};
    const unsigned char cp949_ttom[] = {0x8C, 0x63};
    bool found_hangeul = false;
    bool found_ttom = false;
    for (size_t idx = 0U; idx + sizeof(cp949_hangeul) <= wire_len; ++idx) {
        if (memcmp(wire + idx, cp949_hangeul, sizeof(cp949_hangeul)) == 0) {
            found_hangeul = true;
        }
    }
    for (size_t idx = 0U; idx + sizeof(cp949_ttom) <= wire_len; ++idx) {
        if (memcmp(wire + idx, cp949_ttom, sizeof(cp949_ttom)) == 0) {
            found_ttom = true;
        }
    }
    CHECK(found_hangeul);
    CHECK(found_ttom);
    CHECK(strstr((const char *)wire, "->") != NULL);
    /* Must NOT leak raw UTF-8 bytes of "한" (ED 95 9C). */
    const unsigned char utf8_han[] = {0xED, 0x95, 0x9C};
    bool leaked_utf8 = false;
    for (size_t idx = 0U; idx + sizeof(utf8_han) <= wire_len; ++idx) {
        if (memcmp(wire + idx, utf8_han, sizeof(utf8_han)) == 0) {
            leaked_utf8 = true;
        }
    }
    CHECK(!leaked_utf8);

    /* Regression: unmappable emoji must NOT overwrite offset 0 of output buffer. */
    ctx.output_kind = SESSION_OUTPUT_KIND_SYSTEM;
    wire_len = capture_session_write(&ctx, emit_raw_channel, "한글 🚀 끝",
                                     wire, sizeof(wire));
    CHECK(wire_len >= 4U);
    CHECK_MEM_EQ(wire, cp949_hangeul, sizeof(cp949_hangeul));

    /* Interactive local echo of UTF-8 "가" writes valid CP949 B0 A1 (not "???"). */
    wire_len = capture_session_write(&ctx, emit_echo_bytes, "\xEA\xB0\x80",
                                     wire, sizeof(wire));
    const unsigned char cp949_ga[] = {0xB0, 0xA1};
    CHECK_EQ(wire_len, sizeof(cp949_ga));
    CHECK_MEM_EQ(wire, cp949_ga, sizeof(cp949_ga));

    /* Explicit East Asian codepages via /retro on <codepage>. */
    CHECK(command_output(&ctx, "/retro on euc-kr", out, sizeof(out)));
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_EUC_KR);
    CHECK_EQ(ctx.ui_language, SESSION_UI_LANGUAGE_KO);

    CHECK(command_output(&ctx, "/retro on euc-jp", out, sizeof(out)));
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_EUC_JP);
    CHECK_EQ(ctx.ui_language, SESSION_UI_LANGUAGE_JP);
    wire_len = capture_session_write(&ctx, emit_raw_channel, "日本語", wire,
                                     sizeof(wire));
    const unsigned char eucjp_nihongo[] = {0xC6, 0xFC, 0xCB, 0xDC, 0xB8, 0xEC};
    CHECK_EQ(wire_len, sizeof(eucjp_nihongo));
    CHECK_MEM_EQ(wire, eucjp_nihongo, sizeof(eucjp_nihongo));

    CHECK(command_output(&ctx, "/retro on big5", out, sizeof(out)));
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_CP950);
    CHECK_EQ(ctx.ui_language, SESSION_UI_LANGUAGE_ZH);
    wire_len = capture_session_write(&ctx, emit_raw_channel, "繁體中文", wire,
                                     sizeof(wire));
    const unsigned char big5_trad[] = {0xC1, 0x63, 0xC5, 0xE9,
                                       0xA4, 0xA4, 0xA4, 0xE5};
    CHECK_EQ(wire_len, sizeof(big5_trad));
    CHECK_MEM_EQ(wire, big5_trad, sizeof(big5_trad));

    /* /iyagi on preserves UTF-8 keyboard (must not be clobbered by refresh). */
    CHECK(command_output(&ctx, "/iyagi on", out, sizeof(out)));
    CHECK(!ctx.cp437_input_enabled);
    CHECK(ctx.hybrid_output_mode);
    CHECK_EQ(ctx.cp437_output_scope, SESSION_CP437_SCOPE_SYSTEM_ONLY);
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_CP949);
    CHECK(command_output(&ctx, "/iyagi status", out, sizeof(out)));
    CHECK(strstr(out, "IYAGI profile: enabled") != NULL);

    /* New East Asian encodings route safely into existing room slots. */
    ctx.multilingual_route_enabled = true;
    ctx.cp437_input_enabled = true;
    chat_history_entry_t stored = {0};
    ctx.active_codepage = SESSION_CODEPAGE_EUC_KR;
    CHECK(host_history_record_user(host, &ctx, "안녕하세요", false, &stored));
    CHECK_EQ(stored.room_id, (uint8_t)SESSION_CODEPAGE_CP949 + 1U);
    ctx.active_codepage = SESSION_CODEPAGE_EUC_JP;
    CHECK(host_history_record_user(host, &ctx, "こんにちは", false, &stored));
    CHECK_EQ(stored.room_id, (uint8_t)SESSION_CODEPAGE_CP932 + 1U);
    ctx.active_codepage = SESSION_CODEPAGE_CP950;
    CHECK(host_history_record_user(host, &ctx, "繁體中文", false, &stored));
    CHECK_EQ(stored.room_id, (uint8_t)SESSION_CODEPAGE_CP936 + 1U);

    free_host(host);
}

TEST(session_input_decoder_handles_mbcs_without_spurious_qmark_and_stream_auto)
{
    host_t *host = new_host();
    CHECK(host != NULL);
    session_ctx_t ctx = new_session(host);

    /* Regression: CP949 lead bytes must set pending=true without emitting '?'. */
    ctx.cp437_input_enabled = true;
    ctx.active_codepage = SESSION_CODEPAGE_CP949;
    const unsigned char cp949_in[] = {0xC7, 0xD1, 0xB1, 0xDB, ' ',
                                      0x8C, 0x63, 0xB9, 0xE6};
    char assembled[128] = {0};
    size_t used = 0U;
    for (size_t idx = 0U; idx < sizeof(cp949_in); ++idx) {
        char chunk[32];
        bool pending = false;
        size_t n = session_decode_input_byte(&ctx, cp949_in[idx], chunk,
                                             sizeof(chunk), &pending);
        if (n == 0U) {
            CHECK(pending);
            continue;
        }
        memcpy(assembled + used, chunk, n);
        used += n;
    }
    assembled[used] = '\0';
    CHECK_STR_EQ(assembled, "한글 똠방");

    /* Modern UTF-8 keyboard assembles full 3-byte glyph atomically. */
    ctx.cp437_input_enabled = false;
    ctx.multibyte_input_length = 0U;
    const unsigned char utf8_ga[] = {0xEA, 0xB0, 0x80};
    bool pending = false;
    char out[32];
    CHECK_EQ(session_decode_input_byte(&ctx, utf8_ga[0], out, sizeof(out),
                                       &pending),
             0U);
    CHECK(pending);
    CHECK_EQ(session_decode_input_byte(&ctx, utf8_ga[1], out, sizeof(out),
                                       &pending),
             0U);
    CHECK(pending);
    size_t got = session_decode_input_byte(&ctx, utf8_ga[2], out, sizeof(out),
                                           &pending);
    CHECK_EQ(got, 3U);
    CHECK(!pending);
    CHECK_MEM_EQ(out, utf8_ga, 3U);

    /* Streaming AUTO detection over 1-byte-at-a-time input (Telnet model). */
#ifndef SSH_CHATTER_HAVE_UCHARDET
    int fds[2];
    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    ctx.transport_kind = SESSION_TRANSPORT_TELNET;
    ctx.telnet_fd = fds[1];
    ctx.cp437_input_enabled = true;
    ctx.active_codepage = SESSION_CODEPAGE_AUTO;
    ctx.codepage_ctx = (session_codepage_context_t){0};
    ctx.multibyte_input_length = 0U;

    /* Feed "한글\r" in CP949 with a backspace removing "글" and retyping "가". */
    ctx.telnet_eof = false;
    ctx.telnet_consume_next_lf = false;
    ctx.telnet_pending_valid = false;
    const unsigned char telnet_stream[] = {0xC7, 0xD1, 0xB1, 0xDB, 0x7F,
                                           0xB0, 0xA1, '\r'};
    CHECK_EQ(write(fds[0], telnet_stream, sizeof(telnet_stream)),
             (ssize_t)sizeof(telnet_stream));

    char collected[128] = {0};
    CHECK(session_telnet_collect_line(&ctx, collected, sizeof(collected),
                                      false));
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_CP949);
    CHECK_STR_EQ(collected, "한가");

    /* Verify wide CJK backspace emitted two "\b \b" sequences (6 bytes). */
    close(fds[1]);
    char echo_buf[4096] = {0};
    size_t echo_used = 0U;
    while (echo_used + 1U < sizeof(echo_buf)) {
        ssize_t echo_n = read(fds[0], echo_buf + echo_used,
                              sizeof(echo_buf) - echo_used - 1U);
        if (echo_n <= 0) {
            break;
        }
        echo_used += (size_t)echo_n;
    }
    echo_buf[echo_used] = '\0';
    CHECK(echo_used > 0U);
    CHECK(strstr(echo_buf, "\b \b\b \b") != NULL);

    close(fds[0]);

    /* Regression: aborted UTF-8 recovery "?A" must track each codepoint
     * separately in glyph_sizes and password masking. */
    {
        int pfds[2];
        CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, pfds), 0);
        ctx.transport_kind = SESSION_TRANSPORT_TELNET;
        ctx.telnet_fd = pfds[1];
        ctx.telnet_eof = false;
        ctx.telnet_consume_next_lf = false;
        ctx.telnet_pending_valid = false;
        ctx.cp437_input_enabled = false;
        ctx.active_codepage = SESSION_CODEPAGE_UTF8;
        ctx.codepage_ctx = (session_codepage_context_t){0};
        ctx.multibyte_input_length = 0U;

        const unsigned char masked_in[] = {0xE2, 'A', 0x7F, '\r'};
        CHECK_EQ(write(pfds[0], masked_in, sizeof(masked_in)),
                 (ssize_t)sizeof(masked_in));

        char masked_out[64] = {0};
        CHECK(session_telnet_collect_line(&ctx, masked_out, sizeof(masked_out),
                                          true));
        /* Backspace deletes only 'A', leaving '?'. */
        CHECK_STR_EQ(masked_out, "?");

        close(pfds[1]);
        char mask_echo[128] = {0};
        size_t mask_used = 0U;
        while (mask_used + 1U < sizeof(mask_echo)) {
            ssize_t rn = read(pfds[0], mask_echo + mask_used,
                              sizeof(mask_echo) - mask_used - 1U);
            if (rn <= 0) {
                break;
            }
            mask_used += (size_t)rn;
        }
        mask_echo[mask_used] = '\0';
        CHECK_STR_EQ(mask_echo, "**\b \b\r\n");
        close(pfds[0]);
    }

    /* Regression: streaming AUTO on 中𠀀 (shared GBK prefix + GB18030 4-byte)
     * decodes both characters without losing 𠀀 after locking CP936. */
    {
        int gfds[2];
        CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, gfds), 0);
        ctx.transport_kind = SESSION_TRANSPORT_TELNET;
        ctx.telnet_fd = gfds[1];
        ctx.telnet_eof = false;
        ctx.telnet_consume_next_lf = false;
        ctx.telnet_pending_valid = false;
        ctx.cp437_input_enabled = true;
        ctx.active_codepage = SESSION_CODEPAGE_AUTO;
        ctx.codepage_ctx = (session_codepage_context_t){0};
        ctx.multibyte_input_length = 0U;

        const unsigned char gb_stream[] = {0xD6, 0xD0, 0x95, 0x32,
                                           0x82, 0x36, '\r'};
        CHECK_EQ(write(gfds[0], gb_stream, sizeof(gb_stream)),
                 (ssize_t)sizeof(gb_stream));

        char gb_out[64] = {0};
        CHECK(session_telnet_collect_line(&ctx, gb_out, sizeof(gb_out), false));
        CHECK_STR_EQ(gb_out, "中𠀀");
        close(gfds[1]);
        close(gfds[0]);
    }

    /* Regression: session_read_line keeps /login password bytes verbatim
     * without codepage conversion or '?' substitution, with 1:1 '*' masking. */
    {
        int lfds[2];
        CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, lfds), 0);
        ctx.transport_kind = SESSION_TRANSPORT_TELNET;
        ctx.telnet_fd = lfds[1];
        ctx.telnet_eof = false;
        ctx.telnet_consume_next_lf = false;
        ctx.telnet_pending_valid = false;
        ctx.cp437_input_enabled = true;
        ctx.active_codepage = SESSION_CODEPAGE_CP949;
        ctx.codepage_ctx = (session_codepage_context_t){0};
        ctx.multibyte_input_length = 0U;

        const unsigned char login_in[] = {'/',  'l',  'o',  'g', 'i',  'n',
                                          ' ',  0xB0, 0xA1, 0x7F, 0xA1, '\r'};
        CHECK_EQ(write(lfds[0], login_in, sizeof(login_in)),
                 (ssize_t)sizeof(login_in));

        char login_out[64] = {0};
        CHECK(session_read_line(&ctx, login_out, sizeof(login_out), false));
        const unsigned char expected_login[] = {'/', 'l', 'o',  'g', 'i',
                                                'n', ' ', 0xB0, 0xA1};
        CHECK_EQ(strlen(login_out), sizeof(expected_login));
        CHECK_MEM_EQ(login_out, expected_login, sizeof(expected_login));

        close(lfds[1]);
        char login_echo[128] = {0};
        size_t login_echo_used = 0U;
        while (login_echo_used + 1U < sizeof(login_echo)) {
            ssize_t rn = read(lfds[0], login_echo + login_echo_used,
                              sizeof(login_echo) - login_echo_used - 1U);
            if (rn <= 0) {
                break;
            }
            login_echo_used += (size_t)rn;
        }
        login_echo[login_echo_used] = '\0';
        CHECK_STR_EQ(login_echo, "/login **\b \b*\r\n");
        close(lfds[0]);
    }
#endif

    /* Regression: /retro keyboard utf8 preserves retro output codepage. */
    ctx.transport_kind = SESSION_TRANSPORT_SSH;
    ctx.telnet_fd = -1;
    session_handle_retro(&ctx, "on euc-kr");
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_EUC_KR);
    CHECK(ctx.cp437_input_enabled);
    session_handle_retro(&ctx, "keyboard utf8");
    CHECK(!ctx.cp437_input_enabled);
    CHECK_EQ(ctx.active_codepage, SESSION_CODEPAGE_EUC_KR);

    /* Regression: zero-width combining marks report width 0, CJK reports 2. */
    CHECK_EQ(session_utf8_char_width("\xE3\x82\x99", 3U), 0); /* U+3099 */
    CHECK_EQ(session_utf8_char_width("\xE3\x80\xAA", 3U), 0); /* U+302A */
    CHECK_EQ(session_utf8_char_width("\xEF\xB8\xA0", 3U), 0); /* U+FE20 */
    CHECK_EQ(session_utf8_char_width("한", 3U), 2);

    /* Regression: session_set_input_text & session_clear_input_base reset
     * pending decoder state so history recall cannot leak '?' prefixes. */
    ctx.cp437_input_enabled = false;
    ctx.multibyte_input_buffer[0] = 0xEA;
    ctx.multibyte_input_length = 1U;
    ctx.codepage_ctx.state = 1;
    session_set_input_text(&ctx, "recalled");
    CHECK_EQ(ctx.multibyte_input_length, 0U);
    CHECK_EQ(ctx.codepage_ctx.state, 0);

    ctx.multibyte_input_buffer[0] = 0xEA;
    ctx.multibyte_input_length = 1U;
    ctx.codepage_ctx.state = 1;
    session_clear_input_without_prompt(&ctx);
    CHECK_EQ(ctx.multibyte_input_length, 0U);
    CHECK_EQ(ctx.codepage_ctx.state, 0);

    /* Regression: /retro help label fits completely without truncation. */
    char help_buf[SSH_CHATTER_MESSAGE_LIMIT] = {0};
    bool found_retro_help = false;
    for (size_t idx = 0U;
         idx < sizeof(kSessionHelpExtended) / sizeof(kSessionHelpExtended[0]);
         ++idx) {
        if (kSessionHelpExtended[idx].label != NULL &&
            strncmp(kSessionHelpExtended[idx].label, "retro ", 6U) == 0) {
            session_format_help_line(&ctx, &kSessionHelpExtended[idx],
                                     kSessionHelpExtended[idx].description[0],
                                     help_buf, sizeof(help_buf));
            found_retro_help = true;
            break;
        }
    }
    CHECK(found_retro_help);
    CHECK(strstr(help_buf, "gb18030") != NULL);
    CHECK(strstr(help_buf, "ui <system|chat|all|status|hybrid|utf8|jp>") != NULL);

    free_host(host);
}

static void remove_tree(const char *directory)
{
    DIR *handle = opendir(directory);
    if (handle == NULL) {
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(handle)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        struct stat st;
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            remove_tree(path);
        } else {
            unlink(path);
        }
    }
    closedir(handle);
    rmdir(directory);
}

int main(void)
{
    snprintf(g_dir, sizeof(g_dir), "/tmp/sshc-multilingual-test-%ld",
             (long)getpid());
    remove_tree(g_dir);
    mkdir(g_dir, 0700);
    RUN_TEST(routes_utf8_and_legacy_codepages_but_keeps_ascii_and_cp437);
    RUN_TEST(room_history_and_route_preference_survive_reload);
    RUN_TEST(room_visibility_and_navigation_follow_created_rooms);
    RUN_TEST(unread_room_tracks_read_cursor_and_room_activity);
    RUN_TEST(unread_paging_only_advances_past_displayed_messages);
    RUN_TEST(unread_mentions_include_replies_and_private_messages);
    RUN_TEST(detailed_help_is_localized_and_searchable);
    RUN_TEST(update_command_migrates_records_and_requests_restart);
    RUN_TEST(retro_korean_and_asian_output_encodes_chat_and_preserves_prefix);
    RUN_TEST(session_input_decoder_handles_mbcs_without_spurious_qmark_and_stream_auto);
    remove_tree(g_dir);
    return TEST_REPORT();
}
