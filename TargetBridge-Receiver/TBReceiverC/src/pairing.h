/* pairing.h — which Macs may connect to this Receiver.
 *
 * Every Sender has its own P-256 key. When a Mac connects, the Receiver sends
 * a random challenge and the Sender signs it. A key on the approved list is
 * let in; an unknown one has to prove the six-digit code the Receiver shows
 * on its screen, and is then added to the list.
 *
 * The list holds public keys only, so reading it does not let anyone in.
 *
 * This proves who connects. It does not encrypt the connection.
 */

#ifndef TB_PAIRING_H
#define TB_PAIRING_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define TB_PAIRING_KEY_BYTES      65    /* uncompressed P-256 point */
#define TB_PAIRING_KEY_SIZE       (TB_PAIRING_KEY_BYTES * 2 + 1)
#define TB_PAIRING_NONCE_BYTES    32
#define TB_PAIRING_NONCE_SIZE     (TB_PAIRING_NONCE_BYTES * 2 + 1)
#define TB_PAIRING_SIGNATURE_MAX  80    /* DER; at most 72 bytes for P-256 */
#define TB_PAIRING_SIGNATURE_SIZE (TB_PAIRING_SIGNATURE_MAX * 2 + 1)
#define TB_PAIRING_NAME_SIZE      64
#define TB_PAIRING_MAX_MACS       32

#define TB_PAIRING_CODE_VALID_MS  (2u * 60u * 1000u)
#define TB_PAIRING_ATTEMPTS       3
/* Pause after three wrong codes or Cancel; doubles each time up to an hour,
 * so the code cannot be found by trying. */
#define TB_PAIRING_LOCK_MIN_MS    (60u * 1000u)
#define TB_PAIRING_LOCK_MAX_MS    (60u * 60u * 1000u)

enum tb_pairing_status {
    TB_PAIRING_ACCEPTED = 0,
    TB_PAIRING_CODE_REQUIRED,
    TB_PAIRING_WRONG_CODE,
    TB_PAIRING_LOCKED,
    TB_PAIRING_BUSY,          /* another Mac is being paired */
    TB_PAIRING_NOT_APPROVED,  /* no pairing possible here (sign-in screen) */
    TB_PAIRING_INVALID        /* malformed or wrong signature */
};

struct tb_paired_mac {
    char key[TB_PAIRING_KEY_SIZE];
    char name[TB_PAIRING_NAME_SIZE];
};

struct tb_pairing {
    char path[PATH_MAX];
    uid_t owner;        /* the list only counts if this user owns it */
    int  can_pair;      /* 0: only Macs already on the list (sign-in screen) */
    struct tb_paired_mac macs[TB_PAIRING_MAX_MACS];
    int  count;

    struct tb_paired_mac pending;   /* key "" = nobody is being paired */
    char     code[7];
    uint64_t pending_until_ms;
    int      attempts_left;
    uint64_t locked_until_ms;
    unsigned failed_rounds;
};

/* path may be empty: the list is then empty and cannot be saved. */
void tb_pairing_init(struct tb_pairing *p, const char *path, uid_t owner, int can_pair);
/* Reads the list again. A missing, unsafe or damaged file approves nobody. */
int  tb_pairing_load(struct tb_pairing *p);
int  tb_pairing_save(const struct tb_pairing *p);
/* The list as file text, for the sign-in screen's copy. Returns its length. */
int  tb_pairing_list_text(const struct tb_pairing *p, char *out, size_t size);
/* Whether both lists approve the same Macs. */
int  tb_pairing_same_macs(const struct tb_pairing *a, const struct tb_pairing *b);
int  tb_pairing_find(const struct tb_pairing *p, const char *key);
int  tb_pairing_remove(struct tb_pairing *p, int index);

void tb_pairing_make_nonce(char out[TB_PAIRING_NONCE_SIZE]);

/* The text a Sender signs. code is "" for the plain signature. Returns its
 * length, or -1 if it doesn't fit. */
int  tb_pairing_message(char *out, size_t size, const char *nonce, const char *receiver_id,
                        const char *key, const char *code);

/* Decides about one connection. signature covers the challenge; code_signature
 * ("" = none) also covers the code the user typed on the Sender. */
enum tb_pairing_status tb_pairing_evaluate(struct tb_pairing *p, uint64_t now_ms,
                                           const char *nonce, const char *receiver_id,
                                           const char *key, const char *name,
                                           const char *signature, const char *code_signature);

/* Drops a code that is no longer valid. Returns 1 while a code is shown. */
int  tb_pairing_pending(struct tb_pairing *p, uint64_t now_ms);
/* The user pressed Cancel next to the code. */
void tb_pairing_cancel(struct tb_pairing *p, uint64_t now_ms);

const char *tb_pairing_status_name(enum tb_pairing_status status);

/* pairing_verify.c: ECDSA P-256 with SHA-256 (Security framework). */
int  tb_pairing_verify_signature(const uint8_t *public_key, size_t public_key_len,
                                 const uint8_t *message, size_t message_len,
                                 const uint8_t *signature, size_t signature_len);

#endif
