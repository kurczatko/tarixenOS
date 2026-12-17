/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/security/tls_client.h>
#include <kernel/security/tls_crypto.h>
#include <net/net.h>
#include <kernel/syscalls/random.h>

#define TLS_MAX_PLAINTEXT 16384
#define TLS_MAX_CIPHERTEXT (TLS_MAX_PLAINTEXT + 256)
#define TLS_BUFFER_SIZE (TLS_MAX_CIPHERTEXT + 5)

#define TLS_RECORD_CHANGE_CIPHER 20
#define TLS_RECORD_ALERT 21
#define TLS_RECORD_HANDSHAKE 22
#define TLS_RECORD_APPLICATION 23

#define HS_CLIENT_HELLO 1
#define HS_SERVER_HELLO 2
#define HS_NEW_SESSION_TICKET 4
#define HS_ENCRYPTED_EXTENSIONS 8
#define HS_CERTIFICATE 11
#define HS_CERTIFICATE_VERIFY 15
#define HS_FINISHED 20

#define TLS_CIPHER_AES128_GCM_SHA256 0x1301
#define TLS_GROUP_X25519 29

static uint8_t hs_message_buffer[TLS_BUFFER_SIZE];
static uint32_t hs_message_start;
static uint32_t hs_message_end;

struct tls13_connection {
    struct net_tcp_connection tcp;
    uint8_t receive[TLS_BUFFER_SIZE];
    uint32_t receive_start;
    uint32_t receive_end;
    uint8_t private_key[32];
    uint8_t public_key[32];
    uint8_t shared_secret[32];
    uint8_t handshake_secret[32];
    uint8_t client_hello[512];
    uint16_t client_hello_length;
    uint8_t server_hello[512];
    uint16_t server_hello_length;
    uint8_t client_handshake_secret[32];
    uint8_t server_handshake_secret[32];
    uint8_t client_handshake_key[16];
    uint8_t server_handshake_key[16];
    uint8_t client_handshake_iv[12];
    uint8_t server_handshake_iv[12];
    uint8_t client_application_key[16];
    uint8_t client_application_iv[12];
    uint8_t server_application_key[16];
    uint8_t server_application_iv[12];
    /* osobne liczniki dla handshake i application (RFC 8446, sekcja 5.3) */
    uint64_t client_handshake_sequence;
    uint64_t server_handshake_sequence;
    uint64_t client_application_sequence;
    uint64_t server_application_sequence;
};

int tls_authenticate_server(const char *host, const uint8_t *certificate_body, uint32_t certificate_length,
                            const uint8_t *verify_body, uint32_t verify_length,
                            const uint8_t transcript_hash[32]);

__attribute__((weak)) int tls_authenticate_server(const char *host, const uint8_t *certificate_body,
                                                  uint32_t certificate_length, const uint8_t *verify_body,
                                                  uint32_t verify_length, const uint8_t transcript_hash[32])
{
    (void)host; (void)certificate_body; (void)certificate_length;
    (void)verify_body; (void)verify_length; (void)transcript_hash;
    return 0;
}

static void copy_bytes(uint8_t *destination, const uint8_t *source, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) destination[i] = source[i];
}

static void write16(uint8_t *destination, uint16_t value)
{
    destination[0] = (uint8_t)(value >> 8);
    destination[1] = (uint8_t)value;
}

static uint16_t read16(const uint8_t *source)
{
    return (uint16_t)(((uint16_t)source[0] << 8) | source[1]);
}

static uint32_t read24(const uint8_t *source)
{
    return ((uint32_t)source[0] << 16) | ((uint32_t)source[1] << 8) | source[2];
}

static uint32_t string_length(const char *text)
{
    uint32_t length = 0;
    while (text[length]) length++;
    return length;
}

static void clear_bytes(uint8_t *data, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) data[i] = 0;
}

static void store64(uint8_t *destination, uint64_t value)
{
    for (uint32_t i = 0; i < 8; i++) destination[7 - i] = (uint8_t)(value >> (i * 8));
}

/* Porównanie w stałym czasie. */
static int tls_equal(const uint8_t *a, const uint8_t *b, uint32_t length)
{
    uint8_t difference = 0;
    for (uint32_t i = 0; i < length; i++) difference |= (uint8_t)(a[i] ^ b[i]);
    return difference == 0;
}

static void tls_random(uint8_t *output, uint32_t length)
{
    uint32_t word = 0;
    for (uint32_t i = 0; i < length; i++) {
        if (!(i & 3)) word = random();
        output[i] = (uint8_t)(word >> ((i & 3) * 8));
    }
}

/* Dopisuje tekst do bufora z kontrolą pojemności. */
static int tls_append(char *buffer, uint32_t *length, uint32_t capacity, const char *text)
{
    uint32_t n = string_length(text);
    if (n > capacity - *length) return 0;
    copy_bytes((uint8_t *)buffer + *length, (const uint8_t *)text, n);
    *length += n;
    return 1;
}

/* Nazwa hosta: tylko litery, cyfry, '-' i '.' (bez CR/LF i spacji). */
static int tls_valid_host(const char *host)
{
    uint32_t n = string_length(host);
    if (n == 0 || n > 253) return 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = host[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (!ok) return 0;
    }
    return 1;
}

/* Ścieżka: zaczyna się od '/', tylko widoczny ASCII (bez CR/LF i spacji). */
static int tls_valid_path(const char *path)
{
    uint32_t n = string_length(path);
    if (path[0] != '/' || n > 1024) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)path[i];
        if (c < 0x21 || c > 0x7e) return 0;
    }
    return 1;
}

static uint32_t tls_put_extension(uint8_t *buffer, uint32_t p, uint16_t type, uint16_t length)
{
    write16(buffer + p, type);
    write16(buffer + p + 2, length);
    return p + 4;
}

/* Skrót transkryptu bez modyfikowania kontekstu roboczego. */
static void tls_transcript_digest(const struct sha256_context *hash, uint8_t digest[32])
{
    struct sha256_context copy = *hash;
    sha256_final(&copy, digest);
}

static int tls_send(struct tls13_connection *connection, const uint8_t *data, uint32_t length)
{
    uint32_t sent = 0;
    while (sent < length) {
        int n = net_tcp_send(&connection->tcp, data + sent, length - sent);
        if (n <= 0) return 0;
        sent += (uint32_t)n;
    }
    return 1;
}

static int tls_read_exact(struct tls13_connection *connection, uint8_t *output, uint32_t length)
{
    uint32_t copied = 0;
    while (copied < length) {
        if (connection->receive_start < connection->receive_end) {
            uint32_t available = connection->receive_end - connection->receive_start;
            uint32_t remaining = length - copied;
            uint32_t take = remaining < available ? remaining : available;
            copy_bytes(output + copied, connection->receive + connection->receive_start, take);
            connection->receive_start += take;
            copied += take;
            continue;
        }
        int received = net_tcp_receive(&connection->tcp, connection->receive, sizeof(connection->receive), 5000000);
        if (received <= 0 || (uint32_t)received > sizeof(connection->receive)) return 0;
        connection->receive_start = 0;
        connection->receive_end = (uint32_t)received;
    }
    return 1;
}

/* Czyta surowy nagłówek i treść rekordu (bez deszyfrowania). */
static int tls_read_raw_record(struct tls13_connection *connection, uint8_t *type, uint8_t *data,
                               uint32_t capacity, uint16_t *length)
{
    uint8_t header[5];
    uint16_t record_length;
    if (!tls_read_exact(connection, header, sizeof(header))) return 0;
    if (header[1] != 3) return 0;
    record_length = read16(header + 3);
    if (record_length == 0 || record_length > TLS_MAX_CIPHERTEXT || record_length > capacity) return 0;
    if (!tls_read_exact(connection, data, record_length)) return 0;
    *type = header[0];
    *length = record_length;
    return 1;
}

static uint32_t tls_build_client_hello_extensions(struct tls13_connection *connection, uint8_t *handshake,
                                                  uint32_t p, const char *host, uint32_t host_length)
{
    /* server_name (0) */
    p = tls_put_extension(handshake, p, 0, (uint16_t)(host_length + 5));
    write16(handshake + p, (uint16_t)(host_length + 3)); p += 2;
    handshake[p++] = 0;                                   /* host_name */
    write16(handshake + p, (uint16_t)host_length); p += 2;
    copy_bytes(handshake + p, (const uint8_t *)host, host_length); p += host_length;

    /* supported_groups (10) */
    p = tls_put_extension(handshake, p, 10, 4);
    write16(handshake + p, 2); p += 2;
    write16(handshake + p, TLS_GROUP_X25519); p += 2;

    /* signature_algorithms (13) */
    p = tls_put_extension(handshake, p, 13, 10);
    write16(handshake + p, 8); p += 2;
    write16(handshake + p, 0x0804); p += 2;               /* rsa_pss_rsae_sha256 */
    write16(handshake + p, 0x0805); p += 2;               /* rsa_pss_rsae_sha384 */
    write16(handshake + p, 0x0403); p += 2;               /* ecdsa_secp256r1_sha256 */
    write16(handshake + p, 0x0401); p += 2;               /* rsa_pkcs1_sha256 */

    /* supported_versions (43) - tylko TLS 1.3, raz */
    p = tls_put_extension(handshake, p, 43, 3);
    handshake[p++] = 2;
    write16(handshake + p, 0x0304); p += 2;

    /* psk_key_exchange_modes (45) */
    p = tls_put_extension(handshake, p, 45, 2);
    handshake[p++] = 1;
    handshake[p++] = 1;                                   /* psk_dhe_ke */

    /* key_share (51) */
    p = tls_put_extension(handshake, p, 51, 38);
    write16(handshake + p, 36); p += 2;
    write16(handshake + p, TLS_GROUP_X25519); p += 2;
    write16(handshake + p, 32); p += 2;
    copy_bytes(handshake + p, connection->public_key, 32); p += 32;
    return p;
}

static int tls_build_client_hello(struct tls13_connection *connection, const char *host, uint8_t *record, uint16_t *record_length)
{
    uint32_t host_length = string_length(host);
    uint8_t *handshake = connection->client_hello;
    uint32_t p = 0, extensions_length_at, extensions_start, body_length;

    if (!host_length || host_length > 200) return 0;
    tls_random(connection->private_key, sizeof(connection->private_key));
    x25519_public_key(connection->private_key, connection->public_key);

    handshake[p++] = HS_CLIENT_HELLO;
    p += 3;                                               /* długość - niżej */
    write16(handshake + p, 0x0303); p += 2;               /* legacy_version */
    tls_random(handshake + p, 32); p += 32;               /* random */
    handshake[p++] = 0;                                   /* legacy_session_id: pusty */
    write16(handshake + p, 2); p += 2;                    /* jeden pakiet szyfrów */
    write16(handshake + p, TLS_CIPHER_AES128_GCM_SHA256); p += 2;
    handshake[p++] = 1; handshake[p++] = 0;               /* legacy_compression: null */

    extensions_length_at = p; p += 2;
    extensions_start = p;
    p = tls_build_client_hello_extensions(connection, handshake, p, host, host_length);
    write16(handshake + extensions_length_at, (uint16_t)(p - extensions_start));

    body_length = p - 4;
    handshake[1] = (uint8_t)(body_length >> 16);
    handshake[2] = (uint8_t)(body_length >> 8);
    handshake[3] = (uint8_t)body_length;
    connection->client_hello_length = (uint16_t)p;

    record[0] = TLS_RECORD_HANDSHAKE; record[1] = 3; record[2] = 1;
    write16(record + 3, (uint16_t)p);
    copy_bytes(record + 5, handshake, p);
    *record_length = (uint16_t)(p + 5);
    return 1;
}

static int tls_parse_server_hello(struct tls13_connection *connection, const uint8_t *message, uint32_t length)
{
    const uint8_t *body;
    uint32_t body_length, p, extension_end;
    uint16_t cipher, extension_length;
    int have_version = 0, have_key_share = 0;

    if (length < 4 || message[0] != HS_SERVER_HELLO || read24(message + 1) + 4 != length) return 0;
    body = message + 4;
    body_length = length - 4;
    if (body_length < 40 || read16(body) != 0x0303) return 0;

    p = 2 + 32;
    if (body[p++] != 0) return 0;                         /* musi echo-wać pusty session_id */
    if (p + 2 > body_length) return 0;
    cipher = read16(body + p); p += 2;
    if (cipher != TLS_CIPHER_AES128_GCM_SHA256) return 0; /* tylko to oferujemy */
    if (p + 1 > body_length || body[p++] != 0) return 0;  /* legacy_compression = 0 */
    if (p + 2 > body_length) return 0;
    extension_length = read16(body + p); p += 2;
    if (p + extension_length != body_length) return 0;
    extension_end = p + extension_length;

    while (p + 4 <= extension_end) {
        uint16_t type = read16(body + p);
        uint16_t item_length = read16(body + p + 2);
        p += 4;
        if (item_length > extension_end - p) return 0;
        if (type == 43) {
            if (have_version || item_length != 2 || read16(body + p) != 0x0304) return 0;
            have_version = 1;
        } else if (type == 51) {
            if (have_key_share || item_length != 36 ||
                read16(body + p) != TLS_GROUP_X25519 || read16(body + p + 2) != 32) return 0;
            if (!x25519_shared_secret(connection->private_key, body + p + 4, connection->shared_secret)) return 0;
            have_key_share = 1;
        }
        p += item_length;
    }
    if (p != extension_end) return 0;
    return have_version && have_key_share;
}

static void tls_nonce(const uint8_t iv[12], uint64_t sequence, uint8_t nonce[12])
{
    uint8_t sequence_bytes[12];
    clear_bytes(sequence_bytes, sizeof(sequence_bytes));
    store64(sequence_bytes + 4, sequence);
    for (uint32_t i = 0; i < 12; i++) nonce[i] = iv[i] ^ sequence_bytes[i];
    clear_bytes(sequence_bytes, sizeof(sequence_bytes));
}

static int tls_handshake_keys(struct tls13_connection *connection)
{
    uint8_t empty_hash[32], early_secret[32], derived_secret[32], handshake_secret[32];
    uint8_t transcript_hash[32];
    struct sha256_context hash;
    clear_bytes(empty_hash, sizeof(empty_hash));
    sha256_init(&hash); sha256_final(&hash, empty_hash);
    hkdf_extract_sha256(0, 0, 0, 0, early_secret);
    tls13_expand_label(early_secret, "derived", empty_hash, sizeof(empty_hash), derived_secret, sizeof(derived_secret));
    hkdf_extract_sha256(derived_secret, sizeof(derived_secret), connection->shared_secret, sizeof(connection->shared_secret), handshake_secret);
    sha256_init(&hash);
    sha256_update(&hash, connection->client_hello, connection->client_hello_length);
    sha256_update(&hash, connection->server_hello, connection->server_hello_length);
    sha256_final(&hash, transcript_hash);
    tls13_expand_label(handshake_secret, "c hs traffic", transcript_hash, sizeof(transcript_hash), connection->client_handshake_secret, 32);
    tls13_expand_label(handshake_secret, "s hs traffic", transcript_hash, sizeof(transcript_hash), connection->server_handshake_secret, 32);
    tls13_expand_label(connection->client_handshake_secret, "key", 0, 0, connection->client_handshake_key, 16);
    tls13_expand_label(connection->server_handshake_secret, "key", 0, 0, connection->server_handshake_key, 16);
    tls13_expand_label(connection->client_handshake_secret, "iv", 0, 0, connection->client_handshake_iv, 12);
    tls13_expand_label(connection->server_handshake_secret, "iv", 0, 0, connection->server_handshake_iv, 12);
    copy_bytes(connection->handshake_secret, handshake_secret, 32);
    clear_bytes(empty_hash, sizeof(empty_hash)); clear_bytes(early_secret, sizeof(early_secret));
    clear_bytes(derived_secret, sizeof(derived_secret)); clear_bytes(handshake_secret, sizeof(handshake_secret));
    clear_bytes(transcript_hash, sizeof(transcript_hash));
    return 1;
}

/*
 * Odszyfrowuje rekord in-place. AAD zawiera długość CAŁEGO rekordu (z tagiem).
 * Usuwa padding zerowy i końcowy bajt typu treści (RFC 8446, sekcja 5.2 i 5.4).
 */
static int tls_open_record(const uint8_t key[16], const uint8_t iv[12], uint64_t *sequence,
                           uint8_t *record, uint16_t length, uint8_t *inner_type, uint16_t *plaintext_length)
{
    uint8_t nonce[12], additional[5];
    uint16_t cipher_length;
    uint32_t end;

    if (length < 17) return 0;
    cipher_length = (uint16_t)(length - 16);
    additional[0] = TLS_RECORD_APPLICATION; additional[1] = 3; additional[2] = 3;
    write16(additional + 3, length);
    tls_nonce(iv, *sequence, nonce);
    (*sequence)++;
    if (!aes128_gcm_decrypt(key, nonce, additional, sizeof(additional), record, cipher_length, record + cipher_length)) {
        clear_bytes(nonce, sizeof(nonce));
        return 0;
    }
    end = cipher_length;
    while (end > 0 && record[end - 1] == 0) end--;
    clear_bytes(nonce, sizeof(nonce));
    if (end == 0) return 0;
    *inner_type = record[end - 1];
    *plaintext_length = (uint16_t)(end - 1);
    return 1;
}

/* Szyfruje dane wraz z końcowym bajtem typu treści i wysyła rekord. */
static int tls_seal_record(struct tls13_connection *connection, const uint8_t key[16], const uint8_t iv[12],
                           uint64_t *sequence, uint8_t inner_type, const uint8_t *data, uint32_t length)
{
    static uint8_t plaintext[TLS_MAX_PLAINTEXT + 1];
    static uint8_t record[TLS_BUFFER_SIZE];
    uint8_t nonce[12], additional[5], tag[16];
    uint32_t inner_length = length + 1;
    uint32_t cipher_length = inner_length + 16;
    int ok;

    if (length > TLS_MAX_PLAINTEXT) return 0;
    copy_bytes(plaintext, data, length);
    plaintext[length] = inner_type;
    additional[0] = TLS_RECORD_APPLICATION; additional[1] = 3; additional[2] = 3;
    write16(additional + 3, (uint16_t)cipher_length);
    tls_nonce(iv, *sequence, nonce);
    (*sequence)++;
    aes128_gcm_encrypt(key, nonce, additional, sizeof(additional), plaintext, inner_length, tag);
    record[0] = TLS_RECORD_APPLICATION; record[1] = 3; record[2] = 3;
    write16(record + 3, (uint16_t)cipher_length);
    copy_bytes(record + 5, plaintext, inner_length);
    copy_bytes(record + 5 + inner_length, tag, 16);
    ok = tls_send(connection, record, 5 + cipher_length);
    clear_bytes(plaintext, sizeof(plaintext));
    clear_bytes(record, sizeof(record));
    clear_bytes(nonce, sizeof(nonce));
    clear_bytes(tag, sizeof(tag));
    return ok;
}

/* Czyta wiadomości handshake; zaszyfrowane rekordy są odszyfrowywane. */
static int tls_read_handshake_message(struct tls13_connection *connection, int encrypted,
                                      uint8_t *message_type, uint8_t **message, uint32_t *message_length)
{
    for (;;) {
        uint32_t available = hs_message_end - hs_message_start;
        if (available >= 4) {
            uint32_t body_length = read24(hs_message_buffer + hs_message_start + 1);
            uint32_t total = 4 + body_length;
            if (total > TLS_BUFFER_SIZE) return 0;
            if (available >= total) {
                *message_type = hs_message_buffer[hs_message_start];
                *message = hs_message_buffer + hs_message_start;
                *message_length = total;
                hs_message_start += total;
                return 1;
            }
        }
        if (hs_message_start > 0) {
            uint32_t remaining = hs_message_end - hs_message_start;
            for (uint32_t i = 0; i < remaining; i++) hs_message_buffer[i] = hs_message_buffer[hs_message_start + i];
            hs_message_start = 0;
            hs_message_end = remaining;
        }
        if (hs_message_end >= TLS_BUFFER_SIZE) return 0;

        {
            uint8_t *destination = hs_message_buffer + hs_message_end;
            uint32_t capacity = TLS_BUFFER_SIZE - hs_message_end;
            uint8_t outer_type = 0;
            uint16_t record_length = 0;

            if (!tls_read_raw_record(connection, &outer_type, destination, capacity, &record_length)) return 0;
            if (outer_type == TLS_RECORD_CHANGE_CIPHER) {
                /* kompatybilność middlebox: tylko CCS z bajtem 0x01 */
                if (record_length != 1 || destination[0] != 1) return 0;
                continue;
            }
            if (!encrypted) {
                if (outer_type != TLS_RECORD_HANDSHAKE) return 0;
                hs_message_end += record_length;
            } else {
                uint8_t inner_type = 0;
                uint16_t plaintext_length = 0;
                if (outer_type != TLS_RECORD_APPLICATION) return 0;
                if (!tls_open_record(connection->server_handshake_key, connection->server_handshake_iv,
                                     &connection->server_handshake_sequence, destination, record_length,
                                     &inner_type, &plaintext_length)) return 0;
                if (inner_type != TLS_RECORD_HANDSHAKE) return 0;
                hs_message_end += plaintext_length;
            }
        }
    }
}

static int tls_derive_app_keys(struct tls13_connection *connection, const uint8_t transcript_hash[32])
{
    uint8_t client_app_secret[32], server_app_secret[32];
    tls13_expand_label(connection->handshake_secret, "c ap traffic", transcript_hash, 32, client_app_secret, 32);
    tls13_expand_label(connection->handshake_secret, "s ap traffic", transcript_hash, 32, server_app_secret, 32);
    tls13_expand_label(client_app_secret, "key", 0, 0, connection->client_application_key, 16);
    tls13_expand_label(client_app_secret, "iv", 0, 0, connection->client_application_iv, 12);
    tls13_expand_label(server_app_secret, "key", 0, 0, connection->server_application_key, 16);
    tls13_expand_label(server_app_secret, "iv", 0, 0, connection->server_application_iv, 12);
    clear_bytes(client_app_secret, sizeof(client_app_secret));
    clear_bytes(server_app_secret, sizeof(server_app_secret));
    return 1;
}

/* Sprawdza Finished serwera: HMAC(server_finished_key, transcript) w stałym czasie. */
static int tls_verify_server_finished(struct tls13_connection *connection, const uint8_t transcript[32], const uint8_t received[32])
{
    uint8_t finished_key[32], expected[32];
    int ok;
    tls13_expand_label(connection->server_handshake_secret, "finished", 0, 0, finished_key, 32);
    hmac_sha256(finished_key, 32, transcript, 32, expected);
    ok = tls_equal(expected, received, 32);
    clear_bytes(finished_key, sizeof(finished_key));
    clear_bytes(expected, sizeof(expected));
    return ok;
}

/* Czyta rekord aplikacyjny; zwraca typ treści i wskaźnik na odszyfrowany tekst. */
static int tls_read_app_record(struct tls13_connection *connection, uint8_t *inner_type, uint8_t **plaintext, uint16_t *plaintext_length)
{
    static uint8_t app_record[TLS_BUFFER_SIZE];
    uint8_t outer_type = 0;
    uint16_t record_length = 0;

    if (!tls_read_raw_record(connection, &outer_type, app_record, sizeof(app_record), &record_length)) return 0;
    if (outer_type != TLS_RECORD_APPLICATION) return 0;
    if (!tls_open_record(connection->server_application_key, connection->server_application_iv,
                         &connection->server_application_sequence, app_record, record_length,
                         inner_type, plaintext_length)) return 0;
    *plaintext = app_record;
    return 1;
}

int tls13_https_get(const char *host, uint16_t port, const char *path, char *response, uint32_t capacity)
{
    static struct tls13_connection connection;
    static uint8_t record[TLS_BUFFER_SIZE];
    static uint8_t certificate_body[TLS_BUFFER_SIZE];
    uint8_t transcript_digest[32];
    uint8_t certificate_digest[32];
    uint8_t finished_digest[32];
    uint16_t record_length = 0;
    uint32_t certificate_length = 0;
    uint32_t used = 0;
    int step = 0;
    int result = -1;
    struct sha256_context hash;

    if (!host || !path || !response || capacity < 2 || !port) return -1;
    if (!tls_valid_host(host) || !tls_valid_path(path)) return -1;
    clear_bytes((uint8_t *)&connection, sizeof(connection));
    hs_message_start = 0;
    hs_message_end = 0;
    response[0] = 0;

    if (net_tcp_connect(&connection.tcp, host, port) < 0) return -1;

    if (!tls_build_client_hello(&connection, host, record, &record_length) ||
        !tls_send(&connection, record, record_length)) { result = -2; goto done; }

    {
        uint8_t *server_hello = 0;
        uint32_t server_hello_length = 0;
        uint8_t server_hello_type = 0;
        if (!tls_read_handshake_message(&connection, 0, &server_hello_type, &server_hello, &server_hello_length) ||
            server_hello_type != HS_SERVER_HELLO || hs_message_start != hs_message_end) { result = -3; goto done; }
        if (server_hello_length > sizeof(connection.server_hello)) { result = -4; goto done; }
        copy_bytes(connection.server_hello, server_hello, server_hello_length);
        connection.server_hello_length = (uint16_t)server_hello_length;
        if (!tls_parse_server_hello(&connection, connection.server_hello, server_hello_length)) { result = -4; goto done; }
    }

    if (!tls_handshake_keys(&connection)) { result = -5; goto done; }

    sha256_init(&hash);
    sha256_update(&hash, connection.client_hello, connection.client_hello_length);
    sha256_update(&hash, connection.server_hello, connection.server_hello_length);

    /* Kolejność: EncryptedExtensions, Certificate, CertificateVerify, Finished. */
    for (;;) {
        uint8_t *message = 0;
        uint32_t message_length = 0;
        uint8_t message_type = 0;
        const uint8_t *body;
        uint32_t body_length;

        if (!tls_read_handshake_message(&connection, 1, &message_type, &message, &message_length)) { result = -6; goto done; }
        body = message + 4;
        body_length = message_length - 4;

        if (step == 0) {
            if (message_type != HS_ENCRYPTED_EXTENSIONS) { result = -7; goto done; }
            step = 1;
        } else if (step == 1) {
            if (message_type != HS_CERTIFICATE || body_length > sizeof(certificate_body)) { result = -7; goto done; }
            copy_bytes(certificate_body, body, body_length);
            certificate_length = body_length;
            step = 2;
        } else if (step == 2) {
            if (message_type != HS_CERTIFICATE_VERIFY) { result = -7; goto done; }
            tls_transcript_digest(&hash, certificate_digest);
            if (!tls_authenticate_server(host, certificate_body, certificate_length, body, body_length, certificate_digest)) {
                result = -12;
                goto done;
            }
            step = 3;
        } else {
            if (message_type != HS_FINISHED || body_length != 32) { result = -7; goto done; }
            tls_transcript_digest(&hash, finished_digest);
            if (!tls_verify_server_finished(&connection, finished_digest, body)) { result = -13; goto done; }
            sha256_update(&hash, message, message_length);
            break;
        }
        sha256_update(&hash, message, message_length);
    }

    tls_transcript_digest(&hash, transcript_digest);
    if (!tls_derive_app_keys(&connection, transcript_digest)) { result = -8; goto done; }

    /* Finished klienta: wysyłany rekordem szyfrowanym kluczami handshake. */
    {
        uint8_t finished_key[32], verify_data[32], finished[36];
        int ok;
        tls13_expand_label(connection.client_handshake_secret, "finished", 0, 0, finished_key, 32);
        hmac_sha256(finished_key, 32, transcript_digest, 32, verify_data);
        finished[0] = HS_FINISHED; finished[1] = 0; finished[2] = 0; finished[3] = 32;
        copy_bytes(finished + 4, verify_data, 32);
        ok = tls_seal_record(&connection, connection.client_handshake_key, connection.client_handshake_iv,
                             &connection.client_handshake_sequence, TLS_RECORD_HANDSHAKE, finished, sizeof(finished));
        clear_bytes(finished_key, sizeof(finished_key));
        clear_bytes(verify_data, sizeof(verify_data));
        clear_bytes(finished, sizeof(finished));
        if (!ok) { result = -9; goto done; }
    }

    /* Żądanie HTTP: host i ścieżka są już zwalidowane (brak CR/LF). */
    {
        char request[1536];
        uint32_t request_length = 0;
        if (!tls_append(request, &request_length, sizeof(request), "GET ") ||
            !tls_append(request, &request_length, sizeof(request), path) ||
            !tls_append(request, &request_length, sizeof(request), " HTTP/1.1\r\nHost: ") ||
            !tls_append(request, &request_length, sizeof(request), host) ||
            !tls_append(request, &request_length, sizeof(request), "\r\nConnection: close\r\n\r\n") ||
            !tls_seal_record(&connection, connection.client_application_key, connection.client_application_iv,
                             &connection.client_application_sequence, TLS_RECORD_APPLICATION,
                             (const uint8_t *)request, request_length)) { result = -10; goto done; }
    }

    /* Odczyt odpowiedzi. Brak close_notify przy zamknięciu TCP = możliwe obcięcie. */
    result = -14;
    for (;;) {
        uint8_t inner_type = 0;
        uint8_t *plaintext = 0;
        uint16_t plaintext_length = 0;

        if (!tls_read_app_record(&connection, &inner_type, &plaintext, &plaintext_length)) break;
        if (inner_type == TLS_RECORD_APPLICATION) {
            uint32_t room = capacity - 1 - used;
            uint32_t take = plaintext_length < room ? plaintext_length : room;
            copy_bytes((uint8_t *)response + used, plaintext, take);
            used += take;
            if (used + 1 >= capacity) { result = (int)used; break; }
        } else if (inner_type == TLS_RECORD_ALERT) {
            /* close_notify = poziom 1, opis 0 */
            if (plaintext_length == 2 && plaintext[0] == 1 && plaintext[1] == 0) result = (int)used;
            else result = -15;
            break;
        } else if (inner_type == TLS_RECORD_HANDSHAKE && plaintext_length > 0 && plaintext[0] == HS_NEW_SESSION_TICKET) {
            continue;
        } else {
            result = -16;
            break;
        }
    }
    response[used] = 0;

done:
    net_tcp_close(&connection.tcp);
    clear_bytes((uint8_t *)&connection, sizeof(connection));
    clear_bytes(hs_message_buffer, sizeof(hs_message_buffer));
    clear_bytes(certificate_body, sizeof(certificate_body));
    clear_bytes(transcript_digest, sizeof(transcript_digest));
    clear_bytes(certificate_digest, sizeof(certificate_digest));
    clear_bytes(finished_digest, sizeof(finished_digest));
    return result;
}