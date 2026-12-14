#include "especes.h"
#include <string.h>
#include "config.h"

/* Catalogue des plantes d'interieur.
 *
 * POURQUOI CES PLANTES : ce sont celles qu'on trouve reellement dans un
 * appartement francais -- jardinerie, grande surface, cadeau d'inauguration.
 * Une liste de 900 especes dont 850 ne pousseront jamais chez le client
 * n'aide personne a trouver sa plante.
 *
 * COMMENT LIRE LES SEUILS : ce sont des POURCENTAGES D'HUMIDITE, pas des
 * intervalles de jours. Le capteur ne mesure pas "il faut arroser tous les
 * 5 jours" -- il mesure "la terre est seche maintenant". Un intervalle en
 * jours est faux des que la piece change de temperature.
 *
 * D'OU VIENNENT CES VALEURS : profil d'arrosage de la plante (rare, modere,
 * frequent, constant), traduit en deux seuils avec une marge d'hysteresis de
 * 15 a 25 points. Ce sont des POINTS DE DEPART, pas des mesures. Ils seront
 * affines par la calibration 2 points du capteur puis par l'experience reelle
 * sur chaque pot. Toute modification doit s'appuyer sur une observation, pas
 * sur une intuition.
 *
 * L'HYSTERESIS compte : c'est l'ecart entre seuil_arrosage et seuil_arret.
 * Sans elle, une terre pile au seuil relance la pompe a chaque reveil et noie
 * la plante. Plus la plante craint l'eau, plus l'ecart doit etre large.
 *
 * craint_sur_arrosage : la pourriture racinaire tue bien plus de plantes
 * d'interieur que la secheresse. Ce drapeau doit empecher l'interface de
 * proposer un arrosage genereux a ces plantes.
 *
 * Les ids 0 a 17 sont figes. Toute nouvelle espece prend l'id suivant libre.
 */
static const espece_t CATALOGUE[] = {
    /* --- Profil tres econome : laisser secher longuement ----------------- */
    {  0, "generique", "Plante verte (generique)", 25, 45,
       EAU_MODERE, LUMIERE_LUMIERE_INDIRECTE, false,
       "Profil sur : arrosage modere, convient a la plupart des plantes vertes." },

    {  1, "cactus", "Cactus", 8, 25,
       EAU_RARE, LUMIERE_SOLEIL, true,
       "Laisser secher completement. Un cactus meurt d'exces d'eau, pas de soif." },

    {  2, "plante-grasse", "Plante grasse / succulente", 10, 30,
       EAU_RARE, LUMIERE_SOLEIL, true,
       "Laisser secher entre deux arrosages. Tremper la terre tue les racines." },

    {  3, "aloe", "Aloe vera", 10, 30,
       EAU_RARE, LUMIERE_SOLEIL, true,
       "Tres tolere la secheresse. Signe de trop d'eau : feuilles molles et jaunes." },

    {  4, "sansevieria", "Langue de belle-mere (Sansevieria)", 10, 30,
       EAU_FAIBLE, LUMIERE_OMBRE, true,
       "Supporte l'ombre et plusieurs semaines sans eau. Ne pas arroser avant secheresse complete." },

    {  5, "zz", "ZZ plant (Zamioculcas)", 10, 30,
       EAU_FAIBLE, LUMIERE_OMBRE, true,
       "La plante d'interieur la plus toleree. Le surplus d'eau est sa seule vraie menace." },

    /* --- Profil faible : secher entre deux arrosages --------------------- */
    {  6, "pothos", "Pothos (Epipremnum)", 20, 40,
       EAU_FAIBLE, LUMIERE_MI_OMBRE, true,
       "Feuilles molles = soif. Feuilles jaunes = trop d'eau. Arroser quand le dessus est sec." },

    {  7, "monstera", "Monstera (faux philodendron)", 25, 45,
       EAU_MODERE, LUMIERE_LUMIERE_INDIRECTE, true,
       "Terre fraiche mais jamais detrempee. Les trous dans les feuilles se forment a la lumiere." },

    {  8, "ficus-lyrata", "Ficus lyrata (figuier lyre)", 25, 45,
       EAU_MODERE, LUMIERE_LUMIERE_INDIRECTE, false,
       "Deteste demenager : place fixe, et arroser quand le premier tiers est sec." },

    {  9, "chlorophytum", "Plante araignee (Chlorophytum)", 25, 45,
       EAU_MODERE, LUMIERE_MI_OMBRE, false,
       "Pointe des feuilles marron = terre trop seche. Arrosage modere et regulier." },

    { 10, "spathiphyllum", "Fleur de lune (Spathiphyllum)", 30, 50,
       EAU_MODERE, LUMIERE_MI_OMBRE, false,
       "Se referme et s'affaisse pour reclamer de l'eau -- presque un capteur naturel." },

    { 11, "aglaonema", "Aglaonema", 25, 45,
       EAU_FAIBLE, LUMIERE_OMBRE, true,
       "Tolere l'ombre et l'oubli. Sensible a l'eau froide : preferer une eau a temperature." },

    { 12, "dracaena", "Dracaena", 20, 40,
       EAU_FAIBLE, LUMIERE_MI_OMBRE, true,
       "Extremites brunes = calcaire ou air trop sec, pas soif. Arroser parcimonieusement." },

    /* --- Profil modere/exigeant : ne pas laisser secher longtemps -------- */
    { 13, "fougere", "Fougere (Nephrolepis)", 40, 60,
       EAU_FREQUENT, LUMIERE_MI_OMBRE, false,
       "Ne jamais laisser secher : terre fraiche en permanence. Craint surtout l'air sec." },

    { 14, "calathea", "Calathea", 40, 60,
       EAU_FREQUENT, LUMIERE_OMBRE, true,
       "Terre legerement fraiche, jamais detrempee. Sensible a l'eau calcaire et a l'air sec." },

    { 15, "maranta", "Maranta (plante priere)", 40, 60,
       EAU_FREQUENT, LUMIERE_OMBRE, true,
       "Feuilles repliees le soir est normal ; repliees le jour signifie soif." },

    { 16, "basilic", "Basilic", 45, 65,
       EAU_FREQUENT, LUMIERE_SOLEIL, false,
       "Boit beaucoup et flagne vite. Au soleil, verifier tous les deux jours." },

    { 17, "menthe", "Menthe", 45, 70,
       EAU_CONSTANT, LUMIERE_MI_OMBRE, false,
       "Terre toujours fraiche. Ne jamais laisser secher entre deux arrosages." },
};

#define NB (sizeof(CATALOGUE) / sizeof(CATALOGUE[0]))

uint8_t especes_nombre(void)
{
    return (uint8_t)NB;
}

esp_err_t especes_fiche(uint8_t id, const espece_t **fiche)
{
    if (fiche == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Recherche par id, pas par index : les ids doivent pouvoir sauter sans
       qu'un trou dans la table ne fasse retourner la mauvaise espece. */
    for (size_t i = 0; i < NB; i++) {
        if (CATALOGUE[i].id == id) {
            *fiche = &CATALOGUE[i];
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t especes_lire(uint8_t id, const char **nom, uint16_t *seuil_arrosage,
                       uint16_t *seuil_arret)
{
    if (nom == NULL || seuil_arrosage == NULL || seuil_arret == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const espece_t *e = NULL;
    esp_err_t err = especes_fiche(id, &e);
    if (err != ESP_OK) {
        return err;
    }
    *nom = e->nom;
    *seuil_arrosage = e->seuil_arrosage;
    *seuil_arret = e->seuil_arret;
    return ESP_OK;
}

bool especes_trouver(const char *nom, uint8_t *id)
{
    if (nom == NULL || id == NULL || nom[0] == '\0') {
        return false;
    }
    for (size_t i = 0; i < NB; i++) {
        if (strcmp(CATALOGUE[i].nom, nom) == 0) {
            *id = CATALOGUE[i].id;
            return true;
        }
    }
    return false;
}

const char *especes_profil_nom(profil_eau_t profil)
{
    switch (profil) {
    case EAU_RARE:     return "rare";
    case EAU_FAIBLE:   return "faible";
    case EAU_MODERE:   return "modere";
    case EAU_FREQUENT: return "frequent";
    case EAU_CONSTANT: return "constant";
    }
    return "inconnu";
}

const char *especes_lumiere_nom(lumiere_t lumiere)
{
    switch (lumiere) {
    case LUMIERE_OMBRE:               return "ombre";
    case LUMIERE_MI_OMBRE:            return "mi-ombre";
    case LUMIERE_LUMIERE_INDIRECTE:   return "lumiere indirecte";
    case LUMIERE_SOLEIL:              return "soleil";
    }
    return "inconnue";
}

esp_err_t especes_appliquer(uint8_t id, uint32_t intervalle_reveil_s,
                            void *pot_config)
{
    if (pot_config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const espece_t *e = NULL;
    esp_err_t err = especes_fiche(id, &e);
    if (err != ESP_OK) {
        return err;
    }

    pot_config_t *c = (pot_config_t *)pot_config;
    c->espece_id = id;
    c->seuil_arrosage = e->seuil_arrosage;
    c->seuil_arret = e->seuil_arret;
    /* On ne touche pas a la cadence : elle appartient a l'utilisateur, pas a
       l'espece. Changer d'espece ne doit pas deplacer les heures de reveil. */
    (void)intervalle_reveil_s;
    return ESP_OK;
}
