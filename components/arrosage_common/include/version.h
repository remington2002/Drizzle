#pragma once

/** Version du firmware, commune au maitre et aux noeuds. */
#define ARROSAGE_VERSION "0.2.3"

/** Retourne la chaine de version (jamais NULL). */
const char *arrosage_version_string(void);
