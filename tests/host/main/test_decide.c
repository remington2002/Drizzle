/* Decision d'arrosage et catalogue d'especes : logique pure, sans materiel.

   C'est la partie qui decide si une plante boit ou non. Elle doit etre
   testable sur PC, parce qu'une erreur ici noie ou desseche une plante
   pendant des semaines avant qu'on s'en apercoive. */
#include <string.h>
#include "unity.h"
#include "config.h"
#include "decide.h"
#include "especes.h"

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

void test_especes_couvre_les_requises(void)
{
    /* Les plantes qu'on trouve reellement dans un appartement. Si l'une
       disparait du catalogue, l'utilisateur ne peut plus choisir sa plante. */
    const char *requises[] = {
        "generique", "cactus", "plante-grasse", "aloe", "sansevieria", "zz",
        "pothos", "monstera", "ficus-lyrata", "chlorophytum",
        "spathiphyllum", "aglaonema", "dracaena", "fougere",
        "calathea", "maranta", "basilic", "menthe",
    };
    for (size_t i = 0; i < sizeof(requises) / sizeof(requises[0]); i++) {
        uint8_t id = 0;
        TEST_ASSERT_TRUE_MESSAGE(especes_trouver(requises[i], &id), requises[i]);
    }
}

void test_especes_seuils_coherents(void)
{
    /* Toute espece doit avoir des seuils utilisables. Un seuil_arret inferieur
       au seuil_arrosage rendrait l'hysteresis absurde : on arroserait pour
       arreter aussitot. */
    for (uint8_t id = 0; id < especes_nombre(); id++) {
        const espece_t *e = NULL;
        TEST_ASSERT_EQUAL(ESP_OK, especes_fiche(id, &e));
        TEST_ASSERT_NOT_NULL(e);
        TEST_ASSERT_TRUE_MESSAGE(e->seuil_arrosage < e->seuil_arret,
                                 "hysteresis dans le mauvais sens");
        TEST_ASSERT_TRUE_MESSAGE(e->seuil_arret <= 100, "seuil hors pourcentages");
        TEST_ASSERT_TRUE_MESSAGE(e->nom != NULL && e->nom[0] != '\0', "nom vide");
        TEST_ASSERT_TRUE_MESSAGE(e->libelle != NULL && e->libelle[0] != '\0',
                                 "libelle vide");
        TEST_ASSERT_TRUE_MESSAGE(e->conseil != NULL && e->conseil[0] != '\0',
                                 "conseil vide");
    }
}

void test_especes_ids_contigus_et_uniques(void)
{
    /* L'interface parcourt le catalogue par id croissant. Un trou ou un
       doublon ferait disparaitre une espece du menu sans erreur visible. */
    for (uint8_t id = 0; id < especes_nombre(); id++) {
        const espece_t *e = NULL;
        TEST_ASSERT_EQUAL_MESSAGE(ESP_OK, especes_fiche(id, &e),
                                  "id manquant dans le catalogue");
        TEST_ASSERT_EQUAL_UINT8(id, e->id);
    }
}

void test_especes_id_hors_catalogue_refuse(void)
{
    const espece_t *e = NULL;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, especes_fiche(200, &e));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, especes_fiche(especes_nombre(), &e));
}

void test_especes_plantes_gourmandes_arrosent_plus_tot(void)
{
    /* Garde-fou produit : une menthe (constant) doit declencher a un seuil
       PLUS HAUT qu'un cactus (rare). Si l'ordre s'inverse, le catalogue est
       dangereux -- on arroserait le cactus et laisserait secher la menthe. */
    uint8_t id_cactus = 0, id_menthe = 0;
    TEST_ASSERT_TRUE(especes_trouver("cactus", &id_cactus));
    TEST_ASSERT_TRUE(especes_trouver("menthe", &id_menthe));

    const espece_t *c = NULL, *m = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, especes_fiche(id_cactus, &c));
    TEST_ASSERT_EQUAL(ESP_OK, especes_fiche(id_menthe, &m));

    TEST_ASSERT_TRUE_MESSAGE(c->seuil_arrosage < m->seuil_arrosage,
                             "le cactus doit arroser bien plus tard que la menthe");
}

void test_especes_qui_craignent_l_eau_ont_une_marge(void)
{
    /* Une plante sensible a la pourriture racinaire doit avoir une hysteresis
       large : un arrosage qui repart trop tot la tue. */
    for (uint8_t id = 0; id < especes_nombre(); id++) {
        const espece_t *e = NULL;
        TEST_ASSERT_EQUAL(ESP_OK, especes_fiche(id, &e));
        if (e->craint_sur_arrosage) {
            int marge = (int)e->seuil_arret - (int)e->seuil_arrosage;
            TEST_ASSERT_TRUE_MESSAGE(marge >= 15, e->nom);
        }
    }
}

void test_especes_id_stable_entre_appels(void)
{
    /* L'id est ce qui est stocke en NVS : s'il bougeait d'un build a l'autre,
       tous les pots changeraient d'espece apres une mise a jour. */
    uint8_t a = 0, b = 0;
    TEST_ASSERT_TRUE(especes_trouver("basilic", &a));
    TEST_ASSERT_TRUE(especes_trouver("basilic", &b));
    TEST_ASSERT_EQUAL_UINT8(a, b);
}

void test_especes_refuse_nom_inconnu(void)
{
    uint8_t id = 0;
    TEST_ASSERT_FALSE(especes_trouver("plante-qui-n-existe-pas", &id));
    TEST_ASSERT_FALSE(especes_trouver("", &id));
    TEST_ASSERT_FALSE(especes_trouver(NULL, &id));
}

void test_especes_profils_et_lumieres_ont_un_nom(void)
{
    /* Ces libelles partent vers l'interface : un "inconnu" affiche au client
       est un aveu de bug. */
    for (int p = 0; p <= 4; p++) {
        TEST_ASSERT_TRUE(strcmp(especes_profil_nom((profil_eau_t)p), "inconnu") != 0);
    }
    for (int l = 0; l <= 3; l++) {
        TEST_ASSERT_TRUE(strcmp(especes_lumiere_nom((lumiere_t)l), "inconnue") != 0);
    }
}
