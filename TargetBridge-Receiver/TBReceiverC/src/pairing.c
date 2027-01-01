/* pairing.c — see pairing.h. */

#include "pairing.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TB_PAIRING_FILE_MAX 65536

/* ---- Text helpers ----------------------------------------------------- */

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Lower-case hex only, so a key has exactly one spelling. Returns the number
 * of bytes, or -1. */
static int hex_decode(const char *hex, uint8_t *out, size_t out_size) {
    const size_t len = hex ? strlen(hex) : 0;
    if (len == 0 || len % 2 != 0 || len / 2 > out_size) return -1;
    for (size_t i = 0; i < len / 2; i++) {
        const int hi = hex_value(hex[i * 2]);
        const int lo = hex_value(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return (int)(len / 2);
}

static int valid_key(const char *key) {
    uint8_t bytes[TB_PAIRING_KEY_BYTES];
    return hex_decode(key, bytes, sizeof(bytes)) == TB_PAIRING_KEY_BYTES && bytes[0] == 0x04;
}

/* The name comes from the other Mac: one line, no control characters, and no
 * UTF-8 character cut in half at the end. */
static void copy_name(char *out, size_t size, const char *name) {
    size_t n = 0;
    int cut = 0;
    for (const char *c = name ? name : ""; *c; c++) {
        const unsigned char u = (unsigned char)*c;
        if (u < 0x20 || u == 0x7f) continue;
        if (n + 1 >= size) { cut = 1; break; }
        out[n++] = *c;
    }
    if (cut) {
        size_t start = n;
        while (start > 0 && ((unsigned char)out[start - 1] & 0xc0) == 0x80) start--;
        if (start > 0 && (unsigned char)out[start - 1] >= 0xc0) {
            const unsigned char lead = (unsigned char)out[start - 1];
            const size_t need = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : 2;
            if (n - (start - 1) < need) n = start - 1;
        }
    }
    out[n] = '\0';
    if (n == 0) snprintf(out, size, "Mac");
}

/* ---- The approved list ------------------------------------------------ */

void tb_pairing_init(struct tb_pairing *p, const char *path, uid_t owner, int can_pair) {
    memset(p, 0, sizeof(*p));
    snprintf(p->path, sizeof(p->path), "%s", path ? path : "");
    p->owner = owner;
    p->can_pair = can_pair;
    (void)tb_pairing_load(p);
}

int tb_pairing_load(struct tb_pairing *p) {
    p->count = 0;
    if (!p->path[0]) return -1;

    /* Trust only a regular file that its owner alone can write. At the
     * sign-in screen that owner has to be root. */
    const int fd = open(p->path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != p->owner ||
        (st.st_mode & (S_IWGRP | S_IWOTH)) || st.st_size > TB_PAIRING_FILE_MAX) {
        fprintf(stderr, "[pairing] ignoring unsafe approved list\n");
        close(fd);
        return -1;
    }
    FILE *f = fdopen(fd, "r");
    if (!f) { close(fd); return -1; }

    /* One Mac per line: key, space, name. */
    char line[512];
    while (p->count < TB_PAIRING_MAX_MACS && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *space = strchr(line, ' ');
        if (space) *space = '\0';
        if (!valid_key(line) || tb_pairing_find(p, line) >= 0) continue;
        struct tb_paired_mac *mac = &p->macs[p->count++];
        snprintf(mac->key, sizeof(mac->key), "%s", line);
        copy_name(mac->name, sizeof(mac->name), space ? space + 1 : "");
    }
    fclose(f);
    return 0;
}

int tb_pairing_save(const struct tb_pairing *p) {
    if (!p->path[0]) return -1;
    char temp[PATH_MAX + 16];
    snprintf(temp, sizeof(temp), "%s.XXXXXX", p->path);
    const int fd = mkstemp(temp);   /* readable by this user only */
    if (fd < 0) { perror("[pairing] save"); return -1; }
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); unlink(temp); return -1; }
    for (int i = 0; i < p->count; i++) {
        fprintf(f, "%s %s\n", p->macs[i].key, p->macs[i].name);
    }
    const int failed = fflush(f) != 0 || fsync(fd) != 0;
    if (fclose(f) != 0 || failed || rename(temp, p->path) != 0) {
        perror("[pairing] save");
        unlink(temp);
        return -1;
    }
    return 0;
}

int tb_pairing_list_text(const struct tb_pairing *p, char *out, size_t size) {
    size_t used = 0;
    if (size == 0) return -1;
    out[0] = '\0';
    for (int i = 0; i < p->count; i++) {
        const int n = snprintf(out + used, size - used, "%s %s\n", p->macs[i].key, p->macs[i].name);
        if (n < 0 || (size_t)n >= size - used) return -1;
        used += (size_t)n;
    }
    return (int)used;
}

int tb_pairing_same_macs(const struct tb_pairing *a, const struct tb_pairing *b) {
    if (a->count != b->count) return 0;
    for (int i = 0; i < a->count; i++) {
        if (tb_pairing_find(b, a->macs[i].key) < 0) return 0;
    }
    return 1;
}

int tb_pairing_find(const struct tb_pairing *p, const char *key) {
    for (int i = 0; i < p->count; i++) {
        if (strcmp(p->macs[i].key, key) == 0) return i;
    }
    return -1;
}

int tb_pairing_remove(struct tb_pairing *p, int index) {
    if (index < 0 || index >= p->count) return -1;
    memmove(&p->macs[index], &p->macs[index + 1],
            (size_t)(p->count - index - 1) * sizeof(p->macs[0]));
    p->count--;
    return tb_pairing_save(p);
}

/* ---- Deciding about a connection -------------------------------------- */

void tb_pairing_make_nonce(char out[TB_PAIRING_NONCE_SIZE]) {
    uint8_t bytes[TB_PAIRING_NONCE_BYTES];
    arc4random_buf(bytes, sizeof(bytes));
    for (size_t i = 0; i < sizeof(bytes); i++) snprintf(out + i * 2, 3, "%02x", bytes[i]);
}

int tb_pairing_message(char *out, size_t size, const char *nonce, const char *receiver_id,
                       const char *key, const char *code) {
    const int n = snprintf(out, size, "TargetBridge pairing v1\n%s\n%s\n%s\n%s\n",
                           nonce, receiver_id, key, code);
    return n > 0 && (size_t)n < size ? n : -1;
}

static int signature_valid(const char *nonce, const char *receiver_id, const char *key,
                           const char *code, const char *signature) {
    uint8_t key_bytes[TB_PAIRING_KEY_BYTES];
    uint8_t sig[TB_PAIRING_SIGNATURE_MAX];
    char message[512];
    const int key_len = hex_decode(key, key_bytes, sizeof(key_bytes));
    const int sig_len = hex_decode(signature, sig, sizeof(sig));
    const int message_len = tb_pairing_message(message, sizeof(message), nonce, receiver_id, key, code);
    if (key_len != TB_PAIRING_KEY_BYTES || sig_len <= 0 || message_len <= 0) return 0;
    return tb_pairing_verify_signature(key_bytes, (size_t)key_len,
                                       (const uint8_t *)message, (size_t)message_len,
                                       sig, (size_t)sig_len);
}

static void end_round(struct tb_pairing *p) {
    memset(&p->pending, 0, sizeof(p->pending));
    memset(p->code, 0, sizeof(p->code));
}

static void lock_pairing(struct tb_pairing *p, uint64_t now_ms) {
    uint64_t pause = TB_PAIRING_LOCK_MIN_MS;
    for (unsigned i = 0; i < p->failed_rounds && pause < TB_PAIRING_LOCK_MAX_MS; i++) pause *= 2;
    if (pause > TB_PAIRING_LOCK_MAX_MS) pause = TB_PAIRING_LOCK_MAX_MS;
    p->failed_rounds++;
    p->locked_until_ms = now_ms + pause;
    end_round(p);
}

int tb_pairing_pending(struct tb_pairing *p, uint64_t now_ms) {
    if (!p->pending.key[0]) return 0;
    if (now_ms >= p->pending_until_ms) { end_round(p); return 0; }
    return 1;
}

void tb_pairing_cancel(struct tb_pairing *p, uint64_t now_ms) {
    if (p->pending.key[0]) lock_pairing(p, now_ms);
}

enum tb_pairing_status tb_pairing_evaluate(struct tb_pairing *p, uint64_t now_ms,
                                           const char *nonce, const char *receiver_id,
                                           const char *key, const char *name,
                                           const char *signature, const char *code_signature) {
    if (!valid_key(key) || !signature_valid(nonce, receiver_id, key, "", signature)) {
        return TB_PAIRING_INVALID;
    }
    if (tb_pairing_find(p, key) >= 0) return TB_PAIRING_ACCEPTED;
    if (!p->can_pair || p->count >= TB_PAIRING_MAX_MACS) return TB_PAIRING_NOT_APPROVED;

    const int pending = tb_pairing_pending(p, now_ms);
    if (now_ms < p->locked_until_ms) return TB_PAIRING_LOCKED;
    if (pending && strcmp(p->pending.key, key) != 0) return TB_PAIRING_BUSY;

    if (!pending) {
        /* A code typed for an earlier, expired round counts for nothing. */
        snprintf(p->pending.key, sizeof(p->pending.key), "%s", key);
        copy_name(p->pending.name, sizeof(p->pending.name), name);
        snprintf(p->code, sizeof(p->code), "%06u", (unsigned)arc4random_uniform(1000000));
        p->pending_until_ms = now_ms + TB_PAIRING_CODE_VALID_MS;
        p->attempts_left = TB_PAIRING_ATTEMPTS;
        return TB_PAIRING_CODE_REQUIRED;
    }
    if (!code_signature || !code_signature[0]) return TB_PAIRING_CODE_REQUIRED;

    if (!signature_valid(nonce, receiver_id, key, p->code, code_signature)) {
        if (--p->attempts_left > 0) return TB_PAIRING_WRONG_CODE;
        lock_pairing(p, now_ms);
        return TB_PAIRING_LOCKED;
    }
    p->macs[p->count++] = p->pending;
    p->failed_rounds = 0;
    end_round(p);
    if (tb_pairing_save(p) != 0) {
        fprintf(stderr, "[pairing] approved, but the list could not be saved\n");
    }
    return TB_PAIRING_ACCEPTED;
}

const char *tb_pairing_status_name(enum tb_pairing_status status) {
    switch (status) {
    case TB_PAIRING_ACCEPTED:      return "accepted";
    case TB_PAIRING_CODE_REQUIRED: return "code_required";
    case TB_PAIRING_WRONG_CODE:    return "wrong_code";
    case TB_PAIRING_LOCKED:        return "locked";
    case TB_PAIRING_BUSY:          return "busy";
    case TB_PAIRING_NOT_APPROVED:  return "not_approved";
    case TB_PAIRING_INVALID:       break;
    }
    return "invalid";
}
