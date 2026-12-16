#pragma once
/* Harnais minimal compatible Unity, pour tester du C pur avec MSVC.
 * Ne remplace pas Unity complet : seulement TEST_ASSERT* et RUN_TEST. */

#include <stdio.h>
#include <string.h>

extern int unity_tests_run;
extern int unity_tests_failed;

#define TEST_ASSERT(cond)                                            \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            unity_tests_failed++;                                    \
            return;                                                  \
        }                                                            \
    } while (0)

#define TEST_ASSERT_EQUAL(expected, actual)                                                \
    do {                                                                                   \
        long _e = (long)(expected), _a = (long)(actual);                                   \
        if (_e != _a) {                                                                    \
            printf("  FAIL %s:%d: attendu %ld, obtenu %ld\n", __FILE__, __LINE__, _e, _a); \
            unity_tests_failed++;                                                          \
            return;                                                                        \
        }                                                                                  \
    } while (0)

#define TEST_ASSERT_TRUE(cond)                                                                   \
    do {                                                                                         \
        if (!(cond)) {                                                                           \
            printf("  FAIL %s:%d: attendu vrai, obtenu faux (%s)\n", __FILE__, __LINE__, #cond); \
            unity_tests_failed++;                                                                \
            return;                                                                              \
        }                                                                                        \
    } while (0)

/* Compare deux chaines C. Ajoute ici parce que c'est l'assertion dont on a
   besoin des qu'on teste une fonction de formatage : sans elle on ecrit des
   TEST_ASSERT(strcmp(...) == 0), qui affichent « attendu vrai, obtenu faux »
   et n'apprennent rien sur la difference. */
#define TEST_ASSERT_EQUAL_STRING(expected, actual)                                      \
    do {                                                                                \
        const char *_e = (expected), *_a = (actual);                                    \
        if (_e == NULL || _a == NULL || strcmp(_e, _a) != 0) {                          \
            printf("  FAIL %s:%d: attendu \"%s\", obtenu \"%s\"\n", __FILE__, __LINE__, \
                   _e ? _e : "(nul)", _a ? _a : "(nul)");                               \
            unity_tests_failed++;                                                       \
            return;                                                                     \
        }                                                                               \
    } while (0)

#define TEST_ASSERT_FALSE(cond)                                                                  \
    do {                                                                                         \
        if ((cond)) {                                                                            \
            printf("  FAIL %s:%d: attendu faux, obtenu vrai (%s)\n", __FILE__, __LINE__, #cond); \
            unity_tests_failed++;                                                                \
            return;                                                                              \
        }                                                                                        \
    } while (0)

/* Compare deux entiers et signale differents si egaux. */
#define TEST_ASSERT_NOT_EQUAL(expected, actual)                                            \
    do {                                                                                   \
        long _e = (long)(expected), _a = (long)(actual);                                   \
        if (_e == _a) {                                                                    \
            printf("  FAIL %s:%d: les deux valeurs valent %ld\n", __FILE__, __LINE__, _e); \
            unity_tests_failed++;                                                          \
            return;                                                                        \
        }                                                                                  \
    } while (0)

#define TEST_ASSERT_NOT_NULL(p)                                                    \
    do {                                                                           \
        if ((p) == NULL) {                                                         \
            printf("  FAIL %s:%d: pointeur NULL inattendu\n", __FILE__, __LINE__); \
            unity_tests_failed++;                                                  \
            return;                                                                \
        }                                                                          \
    } while (0)

/* Variante avec message : indispensable quand l'assertion est dans une boucle,
   sans quoi on ne sait pas quelle iteration a echoue. */
#define TEST_ASSERT_TRUE_MESSAGE(cond, msg)                                    \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("  FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, msg, #cond); \
            unity_tests_failed++;                                              \
            return;                                                            \
        }                                                                      \
    } while (0)

#define TEST_ASSERT_EQUAL_UINT8(expected, actual)                                          \
    do {                                                                                   \
        unsigned long _e = (unsigned long)(expected), _a = (unsigned long)(actual);        \
        if (_e != _a) {                                                                    \
            printf("  FAIL %s:%d: attendu %lu, obtenu %lu\n", __FILE__, __LINE__, _e, _a); \
            unity_tests_failed++;                                                          \
            return;                                                                        \
        }                                                                                  \
    } while (0)

/* Même chose avec un message : indispensable dans une boucle sur tout le
   catalogue, sinon on ne sait pas quelle espece a echoue. */
#define TEST_ASSERT_EQUAL_MESSAGE(expected, actual, msg)                                        \
    do {                                                                                        \
        long _e = (long)(expected), _a = (long)(actual);                                        \
        if (_e != _a) {                                                                         \
            printf("  FAIL %s:%d: %s (attendu %ld, obtenu %ld)\n", __FILE__, __LINE__, msg, _e, \
                   _a);                                                                         \
            unity_tests_failed++;                                                               \
            return;                                                                             \
        }                                                                                       \
    } while (0)

#define UNITY_BEGIN() (printf("\n=== tests ===\n"), 0)
#define RUN_TEST(fn)                      \
    do {                                  \
        int _avant = unity_tests_failed;  \
        unity_tests_run++;                \
        fn();                             \
        if (unity_tests_failed == _avant) \
            printf("OK   %s\n", #fn);     \
    } while (0)

#define UNITY_END()                                                             \
    do {                                                                        \
        printf("\n%d tests, %d echecs\n", unity_tests_run, unity_tests_failed); \
        return unity_tests_failed;                                              \
    } while (0)
