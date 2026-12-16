#include "decide.h"

action_t decide_action(const pot_config_t *cfg, uint8_t pct, bool maj_due) {
    /* La mise a jour passe avant tout. On ne veut pas qu'une pompe debite
       pendant qu'on reecrit la flash : le noeud redemarre au milieu du cycle
       et la pompe reste alimentee. */
    if (maj_due) {
        return ACTION_SKIP_MAJ;
    }

    if (cfg == NULL) {
        return ACTION_RIEN;
    }

    /* Strictement inferieur : au seuil pile on s'abstient. */
    if (pct < cfg->seuil_arrosage) {
        return ACTION_ARROSER;
    }

    return ACTION_RIEN;
}
