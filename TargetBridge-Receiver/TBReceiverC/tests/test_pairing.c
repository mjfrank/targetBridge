/* test_pairing.c — approved Macs: signatures, codes, pauses and the list file. */

#include "../src/pairing.h"

#include <Security/Security.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct mac { SecKeyRef private_key; char key[TB_PAIRING_KEY_SIZE]; };

static void to_hex(CFDataRef data, char *out) {
    for (CFIndex i = 0; i < CFDataGetLength(data); i++) sprintf(out + i * 2, "%02x", CFDataGetBytePtr(data)[i]);
}

static struct mac make_mac(void) {
    struct mac m;
    int bits = 256;
    CFNumberRef size = CFNumberCreate(NULL, kCFNumberIntType, &bits);
    const void *k[] = { kSecAttrKeyType, kSecAttrKeySizeInBits };
    const void *v[] = { kSecAttrKeyTypeECSECPrimeRandom, size };
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, k, v, 2, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    m.private_key = SecKeyCreateRandomKey(attrs, NULL);
    assert(m.private_key);
    CFDataRef pub = SecKeyCopyExternalRepresentation(SecKeyCopyPublicKey(m.private_key), NULL);
    assert(pub && CFDataGetLength(pub) == TB_PAIRING_KEY_BYTES);
    to_hex(pub, m.key);
    CFRelease(pub);
    CFRelease(attrs);
    CFRelease(size);
    return m;
}

static const char *ID = "11111111-2222-3333-4444-555555555555";

static void sign(const struct mac *m, const char *nonce, const char *id, const char *code, char *out) {
    char text[512];
    const int len = tb_pairing_message(text, sizeof(text), nonce, id, m->key, code);
    assert(len > 0);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)text, len);
    CFDataRef sig = SecKeyCreateSignature(m->private_key, kSecKeyAlgorithmECDSASignatureMessageX962SHA256, data, NULL);
    assert(sig && CFDataGetLength(sig) <= TB_PAIRING_SIGNATURE_MAX);
    to_hex(sig, out);
    CFRelease(sig);
    CFRelease(data);
}

/* One connection with a fresh challenge; code NULL = none typed. */
static enum tb_pairing_status dial(struct tb_pairing *p, uint64_t now, const struct mac *m, const char *code) {
    char nonce[TB_PAIRING_NONCE_SIZE], sig[TB_PAIRING_SIGNATURE_SIZE], code_sig[TB_PAIRING_SIGNATURE_SIZE] = "";
    tb_pairing_make_nonce(nonce);
    sign(m, nonce, ID, "", sig);
    if (code) sign(m, nonce, ID, code, code_sig);
    return tb_pairing_evaluate(p, now, nonce, ID, m->key, "MacBook\n Pro", sig, code_sig);
}

static const char *wrong(const struct tb_pairing *p) {
    return strcmp(p->code, "000000") == 0 ? "000001" : "000000";
}

int main(void) {
    char dir[] = "/tmp/tb-pairing-XXXXXX";
    assert(mkdtemp(dir));
    char path[256], link_path[256];
    snprintf(path, sizeof(path), "%s/approved-macs", dir);
    snprintf(link_path, sizeof(link_path), "%s/link", dir);

    const struct mac a = make_mac(), b = make_mac();
    struct tb_pairing p, q;
    tb_pairing_init(&p, path, getuid(), 1);
    assert(p.count == 0);

    /* Unknown Mac: code, wrong code, right code, and then no code again. */
    assert(dial(&p, 1000, &a, NULL) == TB_PAIRING_CODE_REQUIRED);
    assert(strlen(p.code) == 6 && strcmp(p.pending.name, "MacBook Pro") == 0);
    char code[7];
    strcpy(code, p.code);
    assert(dial(&p, 1100, &a, NULL) == TB_PAIRING_CODE_REQUIRED && strcmp(code, p.code) == 0);
    /* Another Mac cannot take over the round, not even with the right code. */
    assert(dial(&p, 1200, &b, NULL) == TB_PAIRING_BUSY);
    assert(dial(&p, 1200, &b, code) == TB_PAIRING_BUSY);
    assert(dial(&p, 1300, &a, wrong(&p)) == TB_PAIRING_WRONG_CODE);
    assert(dial(&p, 1400, &a, code) == TB_PAIRING_ACCEPTED);
    assert(!tb_pairing_pending(&p, 1400) && p.code[0] == '\0');
    assert(dial(&p, 1500, &a, NULL) == TB_PAIRING_ACCEPTED);
    /* A leftover code from an already approved Mac does no harm. */
    assert(dial(&p, 1500, &a, "123456") == TB_PAIRING_ACCEPTED);

    /* Signatures: replayed, for another Receiver, somebody else's key, garbage. */
    char n1[TB_PAIRING_NONCE_SIZE], n2[TB_PAIRING_NONCE_SIZE], sig[TB_PAIRING_SIGNATURE_SIZE];
    tb_pairing_make_nonce(n1);
    tb_pairing_make_nonce(n2);
    assert(strcmp(n1, n2) != 0);
    sign(&a, n1, ID, "", sig);
    assert(tb_pairing_evaluate(&p, 1, n1, ID, a.key, "x", sig, "") == TB_PAIRING_ACCEPTED);
    assert(tb_pairing_evaluate(&p, 1, n2, ID, a.key, "x", sig, "") == TB_PAIRING_INVALID);
    assert(tb_pairing_evaluate(&p, 1, n1, "other", a.key, "x", sig, "") == TB_PAIRING_INVALID);
    sign(&b, n1, ID, "", sig);
    assert(tb_pairing_evaluate(&p, 1, n1, ID, a.key, "x", sig, "") == TB_PAIRING_INVALID);
    assert(tb_pairing_evaluate(&p, 1, n1, ID, a.key, "x", "", "") == TB_PAIRING_INVALID);
    assert(tb_pairing_evaluate(&p, 1, n1, ID, a.key, "x", "zz", "") == TB_PAIRING_INVALID);
    assert(tb_pairing_evaluate(&p, 1, n1, ID, "", "x", sig, "") == TB_PAIRING_INVALID);
    char off_curve[TB_PAIRING_KEY_SIZE];
    memset(off_curve, '1', sizeof(off_curve) - 1);
    off_curve[sizeof(off_curve) - 1] = '\0';
    memcpy(off_curve, "04", 2);
    assert(tb_pairing_evaluate(&p, 1, n1, ID, off_curve, "x", sig, "") == TB_PAIRING_INVALID);

    /* Three wrong codes: a pause, even for the right code, and it doubles. */
    uint64_t t = 10000;
    assert(dial(&p, t, &b, NULL) == TB_PAIRING_CODE_REQUIRED);
    strcpy(code, p.code);
    assert(dial(&p, t, &b, wrong(&p)) == TB_PAIRING_WRONG_CODE);
    assert(dial(&p, t, &b, wrong(&p)) == TB_PAIRING_WRONG_CODE);
    assert(dial(&p, t, &b, wrong(&p)) == TB_PAIRING_LOCKED);
    assert(dial(&p, t + 1, &b, code) == TB_PAIRING_LOCKED);
    assert(dial(&p, t + 1, &a, NULL) == TB_PAIRING_ACCEPTED);   /* approved Macs still connect */
    t += TB_PAIRING_LOCK_MIN_MS;
    assert(dial(&p, t, &b, NULL) == TB_PAIRING_CODE_REQUIRED);
    tb_pairing_cancel(&p, t);
    assert(dial(&p, t + TB_PAIRING_LOCK_MIN_MS, &b, NULL) == TB_PAIRING_LOCKED);
    t += 2 * TB_PAIRING_LOCK_MIN_MS;
    for (int i = 0; i < 12; i++) {
        assert(dial(&p, t, &b, NULL) == TB_PAIRING_CODE_REQUIRED);
        tb_pairing_cancel(&p, t);
        assert(p.locked_until_ms - t <= TB_PAIRING_LOCK_MAX_MS);
        t = p.locked_until_ms;
    }

    /* An expired code is replaced and not accepted. */
    assert(dial(&p, t, &b, NULL) == TB_PAIRING_CODE_REQUIRED);
    strcpy(code, p.code);
    t += TB_PAIRING_CODE_VALID_MS;
    assert(!tb_pairing_pending(&p, t));
    assert(dial(&p, t, &b, code) == TB_PAIRING_CODE_REQUIRED);
    assert(p.attempts_left == TB_PAIRING_ATTEMPTS);
    assert(dial(&p, t, &b, p.code) == TB_PAIRING_ACCEPTED && p.failed_rounds == 0);

    /* The list survives a restart; the sign-in screen only reads it. */
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    tb_pairing_init(&q, path, getuid(), 0);
    assert(q.count == 2 && strcmp(q.macs[0].name, "MacBook Pro") == 0);
    assert(dial(&q, 1, &a, NULL) == TB_PAIRING_ACCEPTED);
    const struct mac c = make_mac();
    assert(dial(&q, 1, &c, NULL) == TB_PAIRING_NOT_APPROVED && !tb_pairing_pending(&q, 1));

    /* Removing a Mac takes its access away. */
    assert(tb_pairing_remove(&p, 0) == 0 && tb_pairing_remove(&p, 5) != 0);
    assert(tb_pairing_load(&q) == 0 && q.count == 1);
    assert(dial(&q, 1, &a, NULL) == TB_PAIRING_NOT_APPROVED);

    char text[1024];
    assert(tb_pairing_same_macs(&p, &q));
    assert(tb_pairing_list_text(&p, text, sizeof(text)) == (int)strlen(text) && strstr(text, b.key));
    assert(tb_pairing_list_text(&p, text, 20) == -1);

    /* A list owned by somebody else (the sign-in screen expects root). */
    tb_pairing_init(&q, path, getuid() + 1, 0);
    assert(q.count == 0 && !tb_pairing_same_macs(&p, &q));

    /* Links and files others can write approve nobody. */
    assert(symlink(path, link_path) == 0);
    tb_pairing_init(&q, link_path, getuid(), 0);
    assert(q.count == 0);
    assert(chmod(path, 0666) == 0);
    tb_pairing_init(&q, path, getuid(), 0);
    assert(q.count == 0);
    tb_pairing_init(&q, "", getuid(), 0);
    assert(q.count == 0);

    /* Damaged lines are skipped; a long name is cut between characters. */
    FILE *f = fopen(path, "w");
    fprintf(f, "garbage\n04ab short\n%s ", a.key);
    for (int i = 0; i < 40; i++) fputs("ü", f);
    fprintf(f, "\n%s twice\n", a.key);
    fclose(f);
    assert(chmod(path, 0600) == 0);
    tb_pairing_init(&q, path, getuid(), 0);
    assert(q.count == 1 && strlen(q.macs[0].name) == 62);

    unlink(link_path);
    unlink(path);
    rmdir(dir);
    puts("pairing tests passed");
    return 0;
}
