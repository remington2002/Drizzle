/* Validation du stub SHA-256/HMAC contre les vecteurs officiels RFC 4231.
 * Sans ce test, un HMAC faux mais auto-coherent passerait tous les tests. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "mbedtls/md.h"

int unity_tests_run = 0;
int unity_tests_failed = 0;

static void hex(const unsigned char *b, size_t n, char *out) {
    static const char *d = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = d[(b[i] >> 4) & 0xF];
        out[i * 2 + 1] = d[b[i] & 0xF];
    }
    out[n * 2] = 0;
}

static void verifier(const char *nom, const char *cle, const char *data, const char *attendu) {
    unsigned char out[32];
    char h[65];
    const mbedtls_md_info_t *i = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    mbedtls_md_hmac(i, (const unsigned char *)cle, strlen(cle), (const unsigned char *)data,
                    strlen(data), out);
    hex(out, 32, h);
    if (strcmp(h, attendu) == 0) {
        printf("OK   %s\n", nom);
    } else {
        printf("FAIL %s\n     attendu %s\n     obtenu  %s\n", nom, attendu, h);
        unity_tests_failed++;
    }
    unity_tests_run++;
}

int main(void) {
    printf("\n=== vecteurs RFC 4231 ===\n");

    /* Cas 1 : cle 20 octets de 0x0b, data "Hi There" */
    {
        char cle[21], data[] = "Hi There";
        memset(cle, 0x0b, 20);
        cle[20] = 0;
        verifier("RFC4231 cas 1", cle, data,
                 "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    }

    /* Cas 2 : cle "Jefe" */
    verifier("RFC4231 cas 2", "Jefe", "what do ya want for nothing?",
             "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    /* Cas 3 : cle 20 octets de 0xaa, data 50 octets de 0xdd */
    {
        char cle[21], data[51];
        memset(cle, 0xaa, 20);
        cle[20] = 0;
        memset(data, 0xdd, 50);
        data[50] = 0;
        verifier("RFC4231 cas 3", cle, data,
                 "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
    }

    /* Cas 6 : cle 131 octets (> taille du bloc, teste le hachage de la cle) */
    {
        char cle[132];
        memset(cle, 0xaa, 131);
        cle[131] = 0;
        verifier("RFC4231 cas 6", cle, "Test Using Larger Than Block-Size Key - Hash Key First",
                 "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
    }

    /* Cas 7 : cle 131 octets + data longue (depasse un bloc) */
    {
        char cle[132];
        memset(cle, 0xaa, 131);
        cle[131] = 0;
        verifier("RFC4231 cas 7", cle,
                 "This is a test using a larger than block-size key and a larger "
                 "than block-size data. The key needs to be hashed before being "
                 "used by the HMAC algorithm.",
                 "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2");
    }

    printf("\n%d tests, %d echecs\n", unity_tests_run, unity_tests_failed);
    return unity_tests_failed;
}
