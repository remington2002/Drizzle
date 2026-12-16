#include "http_page.h"

#include "embed.h"
#include "esp_err.h"
#include "esp_http_server.h"

/* Les deux fichiers de l'interface, embarques dans le binaire. Les symboles sont
   produits par EMBED_TXTFILES (master/main/CMakeLists.txt) : pas de SPIFFS, une
   image de 896 Ko pour 40 Ko de page serait du gaspillage de flash. */
extern const uint8_t prov_page_debut[] asm("_binary_index_html_start");
extern const uint8_t prov_page_fin[] asm("_binary_index_html_end");
/* Le script est un fichier a part. Dans un bloc unique, une apostrophe oubliee
   empechait le navigateur de definir TOUTES les fonctions : la page devenait
   muette, sans message d'erreur visible. */
extern const uint8_t app_js_debut[] asm("_binary_app_js_start");
extern const uint8_t app_js_fin[] asm("_binary_app_js_end");

esp_err_t http_page_index(httpd_req_t *req) {
    size_t taille = embed_taille(prov_page_debut, prov_page_fin);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    /* Pas de cache : l'interface change a chaque mise a jour du firmware,
       et un navigateur qui garde l'ancienne version ferait croire a un bug. */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)prov_page_debut, taille);
}

/* GET /app.js — le script de la page, embarque a part.
 *
 * Il est servi sans cache long : le script suit le firmware, donc une page
 * gardee par le navigateur piloterait du code qui n'existe plus apres une mise
 * a jour. Un `no-cache` laisse quand meme le navigateur revalider (304) plutot
 * que retransferer 26 Ko a chaque affichage.
 */
esp_err_t http_page_script(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/javascript; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, (const char *)app_js_debut,
                           embed_taille(app_js_debut, app_js_fin));
}
