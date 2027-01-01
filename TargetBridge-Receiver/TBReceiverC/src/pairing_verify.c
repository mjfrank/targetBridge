/* pairing_verify.c — signature check with the Security framework, which has
 * these functions since macOS 10.12 (CryptoKit would need 10.15). */

#include "pairing.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

int tb_pairing_verify_signature(const uint8_t *public_key, size_t public_key_len,
                                const uint8_t *message, size_t message_len,
                                const uint8_t *signature, size_t signature_len) {
    int valid = 0;
    const void *names[] = { kSecAttrKeyType, kSecAttrKeyClass };
    const void *values[] = { kSecAttrKeyTypeECSECPrimeRandom, kSecAttrKeyClassPublic };
    CFDictionaryRef attributes = CFDictionaryCreate(NULL, names, values, 2,
                                                    &kCFTypeDictionaryKeyCallBacks,
                                                    &kCFTypeDictionaryValueCallBacks);
    CFDataRef key_data = CFDataCreate(NULL, public_key, (CFIndex)public_key_len);
    CFDataRef message_data = CFDataCreate(NULL, message, (CFIndex)message_len);
    CFDataRef signature_data = CFDataCreate(NULL, signature, (CFIndex)signature_len);
    if (attributes && key_data && message_data && signature_data) {
        /* Fails for a point that is not on the curve. */
        SecKeyRef key = SecKeyCreateWithData(key_data, attributes, NULL);
        if (key) {
            valid = SecKeyVerifySignature(key, kSecKeyAlgorithmECDSASignatureMessageX962SHA256,
                                          message_data, signature_data, NULL) ? 1 : 0;
            CFRelease(key);
        }
    }
    if (signature_data) CFRelease(signature_data);
    if (message_data) CFRelease(message_data);
    if (key_data) CFRelease(key_data);
    if (attributes) CFRelease(attributes);
    return valid;
}
