#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_http_server.h"

/* Page et script servis par le maitre.
 *
 * Les deux vivent ici et non dans le serveur : ce sont des fichiers embarques
 * dans le binaire (EMBED_TXTFILES), pas de l'API. Les separer permet de les
 * tester sur l'hote -- `taille_embarquee` est une fonction pure, et c'est elle
 * qui a deja casse la page une fois (octet NUL final).
 */

/** GET / — la page d'interface. */
esp_err_t http_page_index(httpd_req_t *req);

/** GET /app.js — le script de la page. */
esp_err_t http_page_script(httpd_req_t *req);
