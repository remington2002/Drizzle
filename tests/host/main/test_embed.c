/* Tests de embed_taille : taille utile d'un fichier embarque.
 *
 * Cette fonction a deja casse l'interface une fois. EMBED_TXTFILES ajoute un
 * octet NUL final ; servi tel quel, le navigateur refusait d'analyser app.js et
 * AUCUNE fonction n'existait dans la page -- sans message, puisque l'erreur
 * tombait dans le code cense afficher les erreurs.
 *
 * Le cas « plusieurs octets NUL » n'est pas theorique : un fichier termine par
 * un saut de ligne donne un NUL auquel s'ajoute celui du compilateur.
 */

#include "embed.h"
#include "unity.h"

void test_embed_taille_sans_octet_nul(void) {
    const uint8_t octets[] = {'a', 'b', 'c'};
    TEST_ASSERT_EQUAL(3, embed_taille(octets, octets + 3));
}

void test_embed_taille_retire_le_nul_final(void) {
    const uint8_t octets[] = {'a', 'b', 'c', 0};
    TEST_ASSERT_EQUAL(3, embed_taille(octets, octets + 4));
}

void test_embed_taille_retire_plusieurs_nuls(void) {
    const uint8_t octets[] = {'a', 'b', 0, 0, 0};
    TEST_ASSERT_EQUAL(2, embed_taille(octets, octets + 5));
}

void test_embed_taille_fichier_vide(void) {
    const uint8_t octets[] = {0};
    TEST_ASSERT_EQUAL(0, embed_taille(octets, octets));
    TEST_ASSERT_EQUAL(0, embed_taille(octets, octets + 1));
}

void test_embed_taille_que_des_nuls(void) {
    const uint8_t octets[] = {0, 0, 0};
    TEST_ASSERT_EQUAL(0, embed_taille(octets, octets + 3));
}

void test_embed_taille_pointeurs_invalides(void) {
    const uint8_t octets[] = {'a'};
    TEST_ASSERT_EQUAL(0, embed_taille(NULL, octets));
    /* fin avant debut : ne doit jamais rendre un size_t enorme. */
    TEST_ASSERT_EQUAL(0, embed_taille(octets + 1, octets));
}

void test_embed_taille_un_octet_utile(void) {
    const uint8_t octets[] = {'{'};
    TEST_ASSERT_EQUAL(1, embed_taille(octets, octets + 1));
}
