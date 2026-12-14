/* Decision d'arrosage et catalogue d'especes : logique pure, sans materiel.

   C'est la partie qui decide si une plante boit ou non. Elle doit etre
   testable sur PC, parce qu'une erreur ici noie ou desseche une plante
   pendant des semaines avant qu'on s'en apercoive. */
#include <string.h>
#include "unity.h"
#include "config.h"
#include "decide.h"

/* ---------------------------------------------------------------- */
/* Paliers de decision                                              */
/* ---------------------------------------------------------------- */

void test_decide_arrose_sous_le_seuil(void)
{
    pot_config_t c = { .seuil_arrosage = 35, .seuil_arret = 45 };
    TEST_ASSERT_EQUAL(ACTION_ARROSER, decide_action(&c, 31, false));
}

void test_decide_arrose_exactement_au_seuil(void)
{
    /* Le seuil est "arroser si STRICTEMENT inferieur" : a 35 on ne fait rien.
       Sans cette borne, un sol pile a 35 relancerait la pompe a chaque reveil. */
    pot_config_t c = { .seuil_arrosage = 35, .seuil_arret = 45 };
    TEST_ASSERT_EQUAL(ACTION_RIEN, decide_action(&c, 35, false));
}

void test_decide_n_arrose_pas_dans_l_hysteresis(void)
{
    /* 40 est entre 35 et 45 : on ne relance pas. C'est tout l'interet de
       l'hysteresis -- eviter les arrosages en rafale. */
    pot_config_t c = { .seuil_arrosage = 35, .seuil_arret = 45 };
    TEST_ASSERT_EQUAL(ACTION_RIEN, decide_action(&c, 40, false));
}

void test_decide_n_arrose_pas_sol_trempe(void)
{
    pot_config_t c = { .seuil_arrosage = 35, .seuil_arret = 45 };
    TEST_ASSERT_EQUAL(ACTION_RIEN, decide_action(&c, 95, false));
}

void test_decide_maj_prioritaire_sur_arrosage(void)
{
    /* Interdiction absolue : jamais de mise a jour pendant qu'on arrose.
       Une pompe qui tourne pendant un flash ne s'arrete pas toute seule. */
    pot_config_t c = { .seuil_arrosage = 35, .seuil_arret = 45 };
    TEST_ASSERT_EQUAL(ACTION_SKIP_MAJ, decide_action(&c, 10, true));
}

void test_decide_maj_ne_declenche_pas_d_arrosage(void)
{
    /* Sol correct + MAJ due : on saute la MAJ sans arroser. */
    pot_config_t c = { .seuil_arrosage = 35, .seuil_arret = 45 };
    TEST_ASSERT_EQUAL(ACTION_SKIP_MAJ, decide_action(&c, 80, true));
}

/* ---------------------------------------------------------------- */
/* Catalogue                                                        */
/* ---------------------------------------------------------------- */

/* Les tests du catalogue d'especes sont passes en Python
   (tools/verifier_catalogue.py) : le catalogue n'est plus une table C, c'est
   le fichier JSON publie. Verifier le JSON verifie donc la vraie source ; les
   tests C ne faisaient que relire la copie. */
