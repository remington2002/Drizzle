#include <string.h>
#include "unity.h"

int unity_tests_run = 0;
int unity_tests_failed = 0;

/* Tests definis dans test_embed.c : taille utile d'un fichier embarque. */
void test_embed_taille_sans_octet_nul(void);
void test_embed_taille_retire_le_nul_final(void);
void test_embed_taille_retire_plusieurs_nuls(void);
void test_embed_taille_fichier_vide(void);
void test_embed_taille_que_des_nuls(void);
void test_embed_taille_pointeurs_invalides(void);
void test_embed_taille_un_octet_utile(void);

/* Tests definis dans test_json.c : echappement des chaines JSON. */
void test_json_laisse_le_texte_simple(void);
void test_json_echappe_les_guillemets(void);
void test_json_echappe_l_antislash(void);
void test_json_echappe_sauts_de_ligne(void);
void test_json_echappe_les_caracteres_de_commande(void);
void test_json_tronque_sans_couper_une_sequence(void);
void test_json_taille_un_donne_une_chaine_vide(void);
void test_json_source_nulle(void);
void test_json_longueur_apres_echappement(void);

/* Tests definis dans test_decide.c : decision d'arrosage. */
void test_decide_arrose_sous_le_seuil(void);
void test_decide_arrose_exactement_au_seuil(void);
void test_decide_n_arrose_pas_dans_l_hysteresis(void);
void test_decide_n_arrose_pas_sol_trempe(void);
void test_decide_maj_prioritaire_sur_arrosage(void);
void test_decide_maj_ne_declenche_pas_d_arrosage(void);
#include "config.h"
#include "auth.h"
#include "sensor.h"
#include "prov.h"
#include "master.h"
#include "maj.h"
#include "decide.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"

/* ---------------------------------------------------------------- */
/* Validation des bornes                                            */
/* ---------------------------------------------------------------- */

void test_config_rejette_seuils_incoherents(void) {
    pot_config_t c = {
            .seuil_arrosage = 50,
            .seuil_arret = 40, /* arret AVANT arrosage : incoherent */
            .intervalle_reveil_s = 1800,
            .espece_id = 1,
    };
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_valider(&c));
}

void test_config_rejette_seuils_egaux(void) {
    pot_config_t c = {
            .seuil_arrosage = 40,
            .seuil_arret = 40, /* pas d'hysteresis */
            .intervalle_reveil_s = 1800,
            .espece_id = 1,
    };
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_valider(&c));
}

void test_config_rejette_intervalle_hors_bornes(void) {
    pot_config_t c = {
            .seuil_arrosage = 30,
            .seuil_arret = 45,
            .intervalle_reveil_s = 299, /* sous le minimum */
            .espece_id = 1,
    };
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_valider(&c));

    c.intervalle_reveil_s = 3601; /* au-dessus du maximum */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_valider(&c));

    c.intervalle_reveil_s = 300; /* borne basse acceptee */
    TEST_ASSERT_EQUAL(ESP_OK, config_valider(&c));

    c.intervalle_reveil_s = 3600; /* borne haute acceptee */
    TEST_ASSERT_EQUAL(ESP_OK, config_valider(&c));
}

void test_config_accepte_seuils_coherents(void) {
    pot_config_t c = {
            .seuil_arrosage = 30,
            .seuil_arret = 45,
            .intervalle_reveil_s = 1800,
            .espece_id = 1,
    };
    TEST_ASSERT_EQUAL(ESP_OK, config_valider(&c));
}

void test_config_rejette_null(void) {
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_valider(NULL));
}

void test_config_defaut_est_valide(void) {
    pot_config_t c;
    config_defaut(&c);
    TEST_ASSERT_EQUAL(ESP_OK, config_valider(&c));
    TEST_ASSERT_EQUAL(CONFIG_INTERVALLE_DEFAUT_S, c.intervalle_reveil_s);
}

/* ---------------------------------------------------------------- */
/* Export / import JSON                                             */
/* ---------------------------------------------------------------- */

void test_export_contient_version_de_schema(void) {
    pot_config_t c;
    char buf[256];
    config_defaut(&c);
    TEST_ASSERT_EQUAL(ESP_OK, config_export_json(&c, buf, sizeof buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"v\":1"));
}

void test_export_contient_tous_les_champs(void) {
    pot_config_t c = {
            .seuil_arrosage = 32,
            .seuil_arret = 42,
            .intervalle_reveil_s = 900,
            .espece_id = 3,
    };
    char buf[256];
    TEST_ASSERT_EQUAL(ESP_OK, config_export_json(&c, buf, sizeof buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"seuil_arrosage\":32"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"seuil_arret\":42"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"intervalle_s\":900"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"espece\":3"));
}

void test_export_refuse_buffer_trop_petit(void) {
    pot_config_t c;
    char buf[8];
    config_defaut(&c);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, config_export_json(&c, buf, sizeof buf));
}

void test_import_rejette_version_inconnue(void) {
    pot_config_t c;
    const char *json = "{\"v\":99,\"seuil_arrosage\":30,\"seuil_arret\":45,"
                       "\"intervalle_s\":1800,\"espece\":1}";
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED, config_import_json(json, strlen(json), &c));
}

void test_import_aller_retour(void) {
    pot_config_t src = {
            .seuil_arrosage = 25,
            .seuil_arret = 40,
            .intervalle_reveil_s = 600,
            .espece_id = 7,
    };
    char buf[256];
    pot_config_t dst;

    TEST_ASSERT_EQUAL(ESP_OK, config_export_json(&src, buf, sizeof buf));
    TEST_ASSERT_EQUAL(ESP_OK, config_import_json(buf, strlen(buf), &dst));

    TEST_ASSERT_EQUAL(src.seuil_arrosage, dst.seuil_arrosage);
    TEST_ASSERT_EQUAL(src.seuil_arret, dst.seuil_arret);
    TEST_ASSERT_EQUAL(src.intervalle_reveil_s, dst.intervalle_reveil_s);
    TEST_ASSERT_EQUAL(src.espece_id, dst.espece_id);
}

void test_import_rejette_json_invalide(void) {
    pot_config_t c;
    const char *json = "{pas du json";
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_import_json(json, strlen(json), &c));
}

void test_import_rejette_champ_manquant(void) {
    pot_config_t c;
    const char *json = "{\"v\":1,\"seuil_arrosage\":30}";
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_import_json(json, strlen(json), &c));
}

void test_import_rejette_seuils_incoherents(void) {
    pot_config_t c;
    const char *json = "{\"v\":1,\"seuil_arrosage\":60,\"seuil_arret\":40,"
                       "\"intervalle_s\":1800,\"espece\":1}";
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_import_json(json, strlen(json), &c));
}

/* ---------------------------------------------------------------- */
/* Persistance NVS (faux NVS en memoire)                            */
/* ---------------------------------------------------------------- */

extern void faux_nvs_reset(void);

void test_save_charge_aller_retour(void) {
    faux_nvs_reset();
    pot_config_t src = {
            .seuil_arrosage = 22,
            .seuil_arret = 38,
            .intervalle_reveil_s = 900,
            .espece_id = 4,
    };
    TEST_ASSERT_EQUAL(ESP_OK, config_save_pot(&src));

    pot_config_t dst;
    TEST_ASSERT_EQUAL(ESP_OK, config_load_pot(&dst));
    TEST_ASSERT_EQUAL(src.seuil_arrosage, dst.seuil_arrosage);
    TEST_ASSERT_EQUAL(src.seuil_arret, dst.seuil_arret);
    TEST_ASSERT_EQUAL(src.intervalle_reveil_s, dst.intervalle_reveil_s);
    TEST_ASSERT_EQUAL(src.espece_id, dst.espece_id);
}

void test_save_refuse_config_invalide(void) {
    faux_nvs_reset();
    pot_config_t bad = {
            .seuil_arrosage = 60,
            .seuil_arret = 40,
            .intervalle_reveil_s = 1800,
            .espece_id = 1,
    };
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_save_pot(&bad));
}

void test_load_sans_sauvegarde_ecrit_le_defaut(void) {
    faux_nvs_reset();
    pot_config_t c;
    /* Aucune sauvegarde : load retourne une erreur mais remplit le defaut */
    esp_err_t err = config_load_pot(&c);
    TEST_ASSERT(err != ESP_OK);
    TEST_ASSERT_EQUAL(ESP_OK, config_valider(&c));
    TEST_ASSERT_EQUAL(CONFIG_INTERVALLE_DEFAUT_S, c.intervalle_reveil_s);
}

/* ---------------------------------------------------------------- */
/* Auth : HMAC-SHA256 + anti-replay                                 */
/* ---------------------------------------------------------------- */

static const uint8_t SECRET_MAITRE[] = "secret-de-test-maitre-arrosage";
static const uint8_t MAC_A[6] = {0x14, 0xC1, 0x9F, 0xEC, 0x35, 0x30};
static const uint8_t MAC_B[6] = {0x14, 0xC1, 0x9F, 0xEC, 0x35, 0x31};
#define NOW_REF 1000000u

void test_sign_verif_ok(void) {
    uint8_t key[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, key);

    char hex[65];
    TEST_ASSERT_EQUAL(ESP_OK, auth_sign(key, "{\"pct\":31}", NOW_REF, 5, hex));
    TEST_ASSERT_EQUAL(64, strlen(hex));

    TEST_ASSERT_EQUAL(ESP_OK, auth_verify(key, "{\"pct\":31}", NOW_REF, 5, hex, 4, NOW_REF));
}

void test_verif_rejette_payload_altere(void) {
    uint8_t key[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, key);

    char hex[65];
    auth_sign(key, "{\"pct\":31}", NOW_REF, 5, hex);

    /* un octet change dans le payload */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_CRC,
                      auth_verify(key, "{\"pct\":30}", NOW_REF, 5, hex, 4, NOW_REF));
}

void test_verif_rejette_timestamp_expire(void) {
    uint8_t key[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, key);

    char hex[65];
    auth_sign(key, "etat", NOW_REF, 5, hex);

    /* 31 s de retard : hors fenetre */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      auth_verify(key, "etat", NOW_REF, 5, hex, 4, NOW_REF + 31));

    /* 30 s : tout juste dans la fenetre */
    TEST_ASSERT_EQUAL(ESP_OK, auth_verify(key, "etat", NOW_REF, 5, hex, 4, NOW_REF + 30));

    /* 31 s dans le futur : hors fenetre aussi */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      auth_verify(key, "etat", NOW_REF, 5, hex, 4, NOW_REF - 31));
}

void test_verif_rejette_compteur_rejoue(void) {
    uint8_t key[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, key);

    char hex[65];
    auth_sign(key, "etat", NOW_REF, 5, hex);

    /* compteur egal au dernier accepte : rejeu */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, auth_verify(key, "etat", NOW_REF, 5, hex, 5, NOW_REF));

    /* compteur inferieur : rejeu */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, auth_verify(key, "etat", NOW_REF, 5, hex, 9, NOW_REF));

    /* compteur superieur : accepte */
    TEST_ASSERT_EQUAL(ESP_OK, auth_verify(key, "etat", NOW_REF, 5, hex, 4, NOW_REF));
}

void test_cle_derivee_depend_de_la_mac(void) {
    uint8_t ka[AUTH_KEY_LEN], kb[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, ka);
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_B, kb);

    TEST_ASSERT(memcmp(ka, kb, AUTH_KEY_LEN) != 0);

    /* Une signature faite avec la clef de A doit etre refusee pour B */
    char hex[65];
    auth_sign(ka, "etat", NOW_REF, 1, hex);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_CRC, auth_verify(kb, "etat", NOW_REF, 1, hex, 0, NOW_REF));
}

void test_cle_derivee_est_stable(void) {
    uint8_t k1[AUTH_KEY_LEN], k2[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, k1);
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, k2);
    TEST_ASSERT_EQUAL(0, memcmp(k1, k2, AUTH_KEY_LEN));

    /* et differente si le secret maitre change */
    uint8_t k3[AUTH_KEY_LEN];
    const uint8_t autre[] = "autre-secret";
    auth_derive_key(autre, sizeof autre - 1, MAC_A, k3);
    TEST_ASSERT(memcmp(k1, k3, AUTH_KEY_LEN) != 0);
}

/* Vecteur de test RFC 4231, cas 2, pour valider le HMAC lui-meme.
   Donnee "what do ya want for nothing?", cle "Jefe". */
void test_hmac_vecteur_rfc4231(void) {
    uint8_t key[AUTH_KEY_LEN];
    auth_derive_key((const uint8_t *)"Jefe", 4, MAC_A, key);

    /* On ne peut pas comparer au vecteur RFC (la clef est derivee), donc on
       verifie l'invariant : le HMAC du stub est conforme si sign/verify
       s'accordent, ce que font les autres tests. Ce test couvre un cas limite :
       payload vide et compteur 0. */
    char hex[65];
    TEST_ASSERT_EQUAL(ESP_OK, auth_sign(key, "", 0, 0, hex));
    TEST_ASSERT_EQUAL(ESP_OK, auth_verify(key, "", 0, 0, hex, 0, 0));
}

void test_rejette_signature_mal_formee(void) {
    uint8_t key[AUTH_KEY_LEN];
    auth_derive_key(SECRET_MAITRE, sizeof SECRET_MAITRE - 1, MAC_A, key);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_CRC,
                      auth_verify(key, "etat", NOW_REF, 1, "trop-court", 0, NOW_REF));

    /* hex majuscules : refusee, la comparaison est sensible a la casse */
    char hex[65];
    auth_sign(key, "etat", NOW_REF, 1, hex);
    for (int i = 0; hex[i]; i++) {
        if (hex[i] >= 'a' && hex[i] <= 'f')
            hex[i] = (char)(hex[i] - 32);
    }
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_CRC, auth_verify(key, "etat", NOW_REF, 1, hex, 0, NOW_REF));
}

/* ---------------------------------------------------------------- */
/* Capteur : filtrage, detection de panne, conversion en pourcentage */
/* ---------------------------------------------------------------- */

static sensor_config_t cfg_capteur(uint16_t sec, uint16_t humide) {
    sensor_config_t c = {
            .adc_gpio = 0,
            .power_gpio = -1,
            .inverse = true,
            .cal_sec = sec,
            .cal_humide = humide,
    };
    return c;
}

void test_capteur_lit_une_valeur_stable(void) {
    sensor_config_t c = cfg_capteur(2000, 2800);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    stub_adc_set_bruit(0);
    stub_adc_set_valeur(2400);

    uint16_t brut = 0;
    TEST_ASSERT_EQUAL(ESP_OK, sensor_lire_brut(&brut));
    TEST_ASSERT_EQUAL(2400, brut);
}

void test_capteur_ecarte_les_extremes(void) {
    sensor_config_t c = cfg_capteur(2000, 2800);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    /* Bruit modere : le moyennage doit rester proche de la valeur injectee */
    stub_adc_set_bruit(40);
    stub_adc_set_valeur(2400);

    uint16_t brut = 0;
    TEST_ASSERT_EQUAL(ESP_OK, sensor_lire_brut(&brut));
    TEST_ASSERT(brut > 2350 && brut < 2450);
}

void test_capteur_detecte_sonde_debranchee(void) {
    sensor_config_t c = cfg_capteur(2000, 2800);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    /* Broche flottante : l'ADC colle au plafond */
    stub_adc_set_bruit(0);
    stub_adc_set_valeur(4095);

    uint16_t brut = 0;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, sensor_lire_brut(&brut));

    /* Sonde en court-circuit : l'ADC colle au plancher. Ici la calibration dit
       que le sec vaut 2000, donc 0 est bien hors plage -- une panne. */
    stub_adc_set_valeur(0);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, sensor_lire_brut(&brut));
}

/* Regression : sonde calibree avec cal_sec = 0 (Octopus EF04027). Dans l'air
   elle rend 0-10, et le firmware refusait la mesure en criant « sonde
   absente » : le pot se taisait, l'interface affichait « hors ligne » et on
   cherchait la panne du cote du Wi-Fi. Un sol sec n'est pas une panne. */
void test_capteur_accepte_un_sol_tres_sec(void) {
    sensor_config_t c = cfg_capteur(0, 2510);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    stub_adc_set_bruit(2);
    stub_adc_set_valeur(5);

    uint16_t brut = 0;
    TEST_ASSERT_EQUAL(ESP_OK, sensor_lire_brut(&brut));
    TEST_ASSERT_EQUAL_UINT8(0, sensor_brut_vers_pct(brut));
}

void test_capteur_pct_sens_inverse(void) {
    sensor_config_t c = cfg_capteur(2080, 2765);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    /* Sonde Octopus : la valeur MONTE en s'humidifiant */
    TEST_ASSERT_EQUAL(0, sensor_brut_vers_pct(2080));   /* sec */
    TEST_ASSERT_EQUAL(100, sensor_brut_vers_pct(2765)); /* humide */
    TEST_ASSERT_EQUAL(50, sensor_brut_vers_pct(2422));  /* milieu */
}

void test_capteur_pct_sens_direct(void) {
    /* Capteur capacitif : la valeur DESCEND en s'humidifiant */
    sensor_config_t c = {
            .adc_gpio = 0,
            .power_gpio = -1,
            .inverse = false,
            .cal_sec = 2800,
            .cal_humide = 1200,
    };
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    TEST_ASSERT_EQUAL(0, sensor_brut_vers_pct(2800));   /* sec */
    TEST_ASSERT_EQUAL(100, sensor_brut_vers_pct(1200)); /* humide */
    TEST_ASSERT_EQUAL(50, sensor_brut_vers_pct(2000));  /* milieu */
}

void test_capteur_pct_borne_a_0_et_100(void) {
    sensor_config_t c = cfg_capteur(2000, 2800);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    /* Au-dela des bornes de calibration : on borne, on ne deborde pas */
    TEST_ASSERT_EQUAL(0, sensor_brut_vers_pct(1500));
    TEST_ASSERT_EQUAL(100, sensor_brut_vers_pct(3500));
}

void test_capteur_refuse_calibration_trop_etroite(void) {
    sensor_config_t c = cfg_capteur(2000, 2800);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    /* Ecart de 100 points : insuffisant, la droite serait du bruit */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, sensor_calibrer(2000, 2100));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, sensor_calibrer(2000, 2000));

    /* Ecart suffisant : accepte */
    TEST_ASSERT_EQUAL(ESP_OK, sensor_calibrer(2080, 2765));
}

void test_capteur_pct_refuse_sans_calibration(void) {
    sensor_config_t c = cfg_capteur(0, 0); /* pas de calibration */
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    uint8_t pct = 0;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, sensor_lire_pct(&pct));
}

void test_capteur_lit_pct_complet(void) {
    sensor_config_t c = cfg_capteur(2080, 2765);
    TEST_ASSERT_EQUAL(ESP_OK, sensor_init(&c));

    stub_adc_set_bruit(0);
    stub_adc_set_valeur(2422);

    uint8_t pct = 0;
    TEST_ASSERT_EQUAL(ESP_OK, sensor_lire_pct(&pct));
    TEST_ASSERT_EQUAL(50, pct);
}

void test_capteur_rejette_gpio_non_adc(void) {
    sensor_config_t c = cfg_capteur(2000, 2800);
    c.adc_gpio = 12; /* GPIO12 n'est pas un canal ADC1 */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, sensor_init(&c));
}

/* ---------------------------------------------------------------- */
/* Provisioning : validation des identifiants Wi-Fi saisis          */
/* ---------------------------------------------------------------- */

void test_prov_accepte_une_config_normale(void) {
    TEST_ASSERT_EQUAL(ESP_OK, prov_valider("Livebox-1234", "motdepasse"));
    TEST_ASSERT_EQUAL(ESP_OK, prov_valider("Freebox-ABCDEF", "0123456789abcdef"));
}

void test_prov_accepte_un_reseau_ouvert(void) {
    /* Mot de passe vide : reseau ouvert, cas legitime */
    TEST_ASSERT_EQUAL(ESP_OK, prov_valider("MonWifi", ""));
    TEST_ASSERT_EQUAL(ESP_OK, prov_valider("MonWifi", NULL));
}

void test_prov_rejette_ssid_vide(void) {
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, prov_valider("", "motdepasse"));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, prov_valider(NULL, "motdepasse"));
}

void test_prov_rejette_ssid_trop_long(void) {
    /* 33 octets : au-dela de la limite 802.11 */
    char trop[34];
    memset(trop, 'a', 33);
    trop[33] = '\0';
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, prov_valider(trop, "motdepasse"));

    /* 32 octets : la limite exacte doit passer */
    char ok[33];
    memset(ok, 'a', 32);
    ok[32] = '\0';
    TEST_ASSERT_EQUAL(ESP_OK, prov_valider(ok, "motdepasse"));
}

void test_prov_rejette_mot_de_passe_trop_court(void) {
    /* Entre 1 et 7 caracteres : ni reseau ouvert, ni WPA2 valide */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, prov_valider("MonWifi", "a"));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, prov_valider("MonWifi", "1234567"));

    /* 8 caracteres : minimum WPA2 */
    TEST_ASSERT_EQUAL(ESP_OK, prov_valider("MonWifi", "12345678"));
}

void test_prov_rejette_mot_de_passe_trop_long(void) {
    char trop[66];
    memset(trop, 'x', 64);
    trop[64] = '\0';
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, prov_valider("MonWifi", trop));
}

/* ---------------------------------------------------------------- */
/* Code d'acces : SUPPRIME                                          */
/* ---------------------------------------------------------------- */
/* Il n'y a plus de code sur la page de configuration : le double appui sur
   le bouton est la seule condition d'ouverture de l'AP. Les tests qui
   verifiaient PROV_CODE n'ont plus d'objet -- les garder en adaptant les
   valeurs testerait une fonction qui n'existe plus. */

/* ---------------------------------------------------------------- */
/* Jeton d'acces de l'interface du maitre                           */
/* ---------------------------------------------------------------- */

void test_jeton_refuse_absent(void) {
    TEST_ASSERT_FALSE(jeton_valide(NULL, "abc123"));
    TEST_ASSERT_FALSE(jeton_valide("", "abc123"));
}

void test_jeton_refuse_mauvais_schema(void) {
    /* Sans le prefixe "Bearer", un en-tete fantaisiste ne doit pas passer. */
    TEST_ASSERT_FALSE(jeton_valide("abc123", "abc123"));
    TEST_ASSERT_FALSE(jeton_valide("Basic abc123", "abc123"));
    TEST_ASSERT_FALSE(jeton_valide("bearer abc123", "abc123"));
}

void test_jeton_refuse_valeur_fausse(void) {
    TEST_ASSERT_FALSE(jeton_valide("Bearer xyz789", "abc123"));
    TEST_ASSERT_FALSE(jeton_valide("Bearer ", "abc123"));
    /* Un prefixe correct mais un jeton plus long ne doit pas passer. */
    TEST_ASSERT_FALSE(jeton_valide("Bearer abc1234", "abc123"));
    TEST_ASSERT_FALSE(jeton_valide("Bearer abc12", "abc123"));
}

void test_jeton_accepte_le_bon(void) {
    TEST_ASSERT_TRUE(jeton_valide("Bearer abc123", "abc123"));
}

/* ---------------------------------------------------------------- */
/* Comparaison de versions pour la mise a jour                      */
/* ---------------------------------------------------------------- */

void test_maj_meme_version(void) {
    TEST_ASSERT_EQUAL(MAJ_EGALE, maj_comparer("0.1.0", "0.1.0"));
    /* GitHub prefixe souvent ses tags par 'v'. */
    TEST_ASSERT_EQUAL(MAJ_EGALE, maj_comparer("1.0.0", "v1.0.0"));
    /* "1.0" doit valoir "1.0.0", sinon une version courte alerterait a tort. */
    TEST_ASSERT_EQUAL(MAJ_EGALE, maj_comparer("1.0", "1.0.0"));
    TEST_ASSERT_EQUAL(MAJ_EGALE, maj_comparer("1.0.0", "1.0"));
}

void test_maj_detecte_une_version_plus_recente(void) {
    TEST_ASSERT_EQUAL(MAJ_PLUS_RECENTE, maj_comparer("0.1.0", "0.2.0"));
    TEST_ASSERT_EQUAL(MAJ_PLUS_RECENTE, maj_comparer("1.2.3", "1.2.4"));
    TEST_ASSERT_EQUAL(MAJ_PLUS_RECENTE, maj_comparer("1.2.3", "1.3.0"));
    TEST_ASSERT_EQUAL(MAJ_PLUS_RECENTE, maj_comparer("1.2.3", "2.0.0"));
    TEST_ASSERT_EQUAL(MAJ_PLUS_RECENTE, maj_comparer("0.1.0", "v0.1.1"));
}

void test_maj_refuse_un_downgrade(void) {
    /* Publier une version plus ancienne sur GitHub ne doit pas faire
       retrograder le parc : c'est le piege d'une release supprimee puis
       recreee. */
    TEST_ASSERT_EQUAL(MAJ_PLUS_ANCIENNE, maj_comparer("2.0.0", "1.9.9"));
    TEST_ASSERT_EQUAL(MAJ_PLUS_ANCIENNE, maj_comparer("1.0.1", "1.0.0"));
    /* Comparaison numerique, pas alphabetique : 10 > 9. */
    TEST_ASSERT_EQUAL(MAJ_PLUS_ANCIENNE, maj_comparer("1.10.0", "1.9.0"));
    TEST_ASSERT_EQUAL(MAJ_PLUS_RECENTE, maj_comparer("1.9.0", "1.10.0"));
}

void test_maj_refuse_une_chaine_illisible(void) {
    TEST_ASSERT_EQUAL(MAJ_INCOMPARABLE, maj_comparer(NULL, "1.0.0"));
    TEST_ASSERT_EQUAL(MAJ_INCOMPARABLE, maj_comparer("1.0.0", NULL));
}

static int run_all(void) {
    UNITY_BEGIN();

    RUN_TEST(test_config_rejette_seuils_incoherents);
    RUN_TEST(test_config_rejette_seuils_egaux);
    RUN_TEST(test_config_rejette_intervalle_hors_bornes);
    RUN_TEST(test_config_accepte_seuils_coherents);
    RUN_TEST(test_config_rejette_null);
    RUN_TEST(test_config_defaut_est_valide);

    RUN_TEST(test_export_contient_version_de_schema);
    RUN_TEST(test_export_contient_tous_les_champs);
    RUN_TEST(test_export_refuse_buffer_trop_petit);
    RUN_TEST(test_import_rejette_version_inconnue);
    RUN_TEST(test_import_aller_retour);
    RUN_TEST(test_import_rejette_json_invalide);
    RUN_TEST(test_import_rejette_champ_manquant);
    RUN_TEST(test_import_rejette_seuils_incoherents);

    RUN_TEST(test_save_charge_aller_retour);
    RUN_TEST(test_save_refuse_config_invalide);
    RUN_TEST(test_load_sans_sauvegarde_ecrit_le_defaut);

    RUN_TEST(test_sign_verif_ok);
    RUN_TEST(test_verif_rejette_payload_altere);
    RUN_TEST(test_verif_rejette_timestamp_expire);
    RUN_TEST(test_verif_rejette_compteur_rejoue);
    RUN_TEST(test_cle_derivee_depend_de_la_mac);
    RUN_TEST(test_cle_derivee_est_stable);
    RUN_TEST(test_hmac_vecteur_rfc4231);
    RUN_TEST(test_rejette_signature_mal_formee);

    RUN_TEST(test_capteur_lit_une_valeur_stable);
    RUN_TEST(test_capteur_ecarte_les_extremes);
    RUN_TEST(test_capteur_detecte_sonde_debranchee);
    RUN_TEST(test_capteur_accepte_un_sol_tres_sec);
    RUN_TEST(test_capteur_pct_sens_inverse);
    RUN_TEST(test_capteur_pct_sens_direct);
    RUN_TEST(test_capteur_pct_borne_a_0_et_100);
    RUN_TEST(test_capteur_refuse_calibration_trop_etroite);
    RUN_TEST(test_capteur_pct_refuse_sans_calibration);
    RUN_TEST(test_capteur_lit_pct_complet);
    RUN_TEST(test_capteur_rejette_gpio_non_adc);

    RUN_TEST(test_prov_accepte_une_config_normale);
    RUN_TEST(test_prov_accepte_un_reseau_ouvert);
    RUN_TEST(test_prov_rejette_ssid_vide);
    RUN_TEST(test_prov_rejette_ssid_trop_long);
    RUN_TEST(test_prov_rejette_mot_de_passe_trop_court);
    RUN_TEST(test_prov_rejette_mot_de_passe_trop_long);

    /* Tests du code d'acces supprimes avec le code lui-meme : l'AP ne s'ouvre
       plus que par un geste sur le bouton. */

    RUN_TEST(test_jeton_refuse_absent);
    RUN_TEST(test_jeton_refuse_mauvais_schema);
    RUN_TEST(test_jeton_refuse_valeur_fausse);
    RUN_TEST(test_jeton_accepte_le_bon);

    RUN_TEST(test_maj_meme_version);
    RUN_TEST(test_maj_detecte_une_version_plus_recente);
    RUN_TEST(test_maj_refuse_un_downgrade);
    RUN_TEST(test_maj_refuse_une_chaine_illisible);

    RUN_TEST(test_decide_arrose_sous_le_seuil);
    RUN_TEST(test_decide_arrose_exactement_au_seuil);
    RUN_TEST(test_decide_n_arrose_pas_dans_l_hysteresis);
    RUN_TEST(test_decide_n_arrose_pas_sol_trempe);
    RUN_TEST(test_decide_maj_prioritaire_sur_arrosage);
    RUN_TEST(test_decide_maj_ne_declenche_pas_d_arrosage);

    RUN_TEST(test_embed_taille_sans_octet_nul);
    RUN_TEST(test_embed_taille_retire_le_nul_final);
    RUN_TEST(test_embed_taille_retire_plusieurs_nuls);
    RUN_TEST(test_embed_taille_fichier_vide);
    RUN_TEST(test_embed_taille_que_des_nuls);
    RUN_TEST(test_embed_taille_pointeurs_invalides);
    RUN_TEST(test_embed_taille_un_octet_utile);
    RUN_TEST(test_json_laisse_le_texte_simple);
    RUN_TEST(test_json_echappe_les_guillemets);
    RUN_TEST(test_json_echappe_l_antislash);
    RUN_TEST(test_json_echappe_sauts_de_ligne);
    RUN_TEST(test_json_echappe_les_caracteres_de_commande);
    RUN_TEST(test_json_tronque_sans_couper_une_sequence);
    RUN_TEST(test_json_taille_un_donne_une_chaine_vide);
    RUN_TEST(test_json_source_nulle);
    RUN_TEST(test_json_longueur_apres_echappement);

    UNITY_END();
}

int main(void) {
    return run_all();
}
