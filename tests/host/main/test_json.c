#include <string.h>

#include "unity.h"
#include "json.h"

/* Le cas de base : une chaine sans caractere special traverse inchangee. */
void test_json_laisse_le_texte_simple(void) {
    char sortie[64];
    json_echapper("Aloe vera", sortie, sizeof sortie);
    TEST_ASSERT_EQUAL_STRING("Aloe vera", sortie);
}

/* Le guillemet est ce qui casse un document : "Ficus \"robusta\"" doit sortir
   avec ses antislashs, sinon le JSON s'arrete au premier guillemet interne. */
void test_json_echappe_les_guillemets(void) {
    char sortie[64];
    json_echapper("Ficus \"robusta\"", sortie, sizeof sortie);
    TEST_ASSERT_EQUAL_STRING("Ficus \\\"robusta\\\"", sortie);
}

/* Un antislash seul doit devenir une paire : sinon la sequence suivante est
   interpretee comme un echappement et le document devient invalide. */
void test_json_echappe_l_antislash(void) {
    char sortie[64];
    json_echapper("C:\\pot", sortie, sizeof sortie);
    TEST_ASSERT_EQUAL_STRING("C:\\\\pot", sortie);
}

/* Les sauts de ligne n'ont pas le droit d'apparaitre crus dans une chaine. */
void test_json_echappe_sauts_de_ligne(void) {
    char sortie[64];
    json_echapper("a\nb\tc\rd", sortie, sizeof sortie);
    TEST_ASSERT_EQUAL_STRING("a\\nb\\tc\\rd", sortie);
}

/* Caractere de commande : forme \u00XX, quatre chiffres, toujours. */
void test_json_echappe_les_caracteres_de_commande(void) {
    char sortie[64];
    json_echapper("a\x01"
                  "b",
                  sortie, sizeof sortie);
    TEST_ASSERT_EQUAL_STRING("a\\u0001b", sortie);
}

/* Tampon trop petit : on tronque, on termine par NUL, et on ne coupe JAMAIS
   une sequence d'echappement au milieu (un \u00 orphelin rend le document
   invalide, alors qu'une chaine courte reste valide). */
void test_json_tronque_sans_couper_une_sequence(void) {
    char sortie[5];
    size_t n = json_echapper("ab\x01", sortie, sizeof sortie);
    /* "ab" (2) + \u0001 (6) ne tient pas dans 5 ; on garde "ab" seul. */
    TEST_ASSERT_EQUAL_STRING("ab", sortie);
    TEST_ASSERT_EQUAL(2, n);
    TEST_ASSERT_TRUE(n < sizeof sortie);
}

/* Taille 1 : on ne peut ecrire que le NUL. */
void test_json_taille_un_donne_une_chaine_vide(void) {
    char sortie[1] = {'x'};
    size_t n = json_echapper("abc", sortie, sizeof sortie);
    TEST_ASSERT_EQUAL(0, n);
    TEST_ASSERT_EQUAL(0, sortie[0]);
}

/* Source NULL : traitee comme vide, jamais dereferencee. */
void test_json_source_nulle(void) {
    char sortie[8] = "xxxxxxx";
    size_t n = json_echapper(NULL, sortie, sizeof sortie);
    TEST_ASSERT_EQUAL(0, n);
    TEST_ASSERT_EQUAL_STRING("", sortie);
}

/* Une chaine echappee doit rester utilisable telle quelle dans un document :
   le controle se fait ici par la longueur attendue, pas par un analyseur JSON
   (le projet n'en embarque pas cote hote). */
void test_json_longueur_apres_echappement(void) {
    char sortie[64];
    size_t n = json_echapper("\"\\", sortie, sizeof sortie);
    TEST_ASSERT_EQUAL(4, n); /* \" puis \\ */
    TEST_ASSERT_EQUAL_STRING("\\\"\\\\", sortie);
}
