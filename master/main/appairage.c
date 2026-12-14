#include "appairage.h"

#include <string.h>

#include "bouton.h"
#include "led.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "secrets.h"

static const char *TAG = "appairage";

/* Fin de la fenetre d'appairage, en ms depuis le demarrage. 0 = fermee.
 *
 * Volontairement PAS en NVS : une autorisation ne doit pas survivre a une
 * coupure de courant. Un boitier qui redemarre redevient muet, c'est le bon
 * defaut pour une operation qui ouvre l'acces a un secret. */
static int64_t s_fenetre_fin_ms = 0;

static int64_t maintenant_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void appairage_ouvrir_fenetre(void)
{
    s_fenetre_fin_ms = maintenant_ms() + (int64_t)APPAIRAGE_FENETRE_S * 1000;
    ESP_LOGW(TAG, "fenetre d'appairage ouverte %d s : appuyez sur le bouton du pot",
             APPAIRAGE_FENETRE_S);
    /* Les deux minutes sont invisibles autrement : sans signal lumineux,
       l'utilisateur appuie, ne voit rien et croit le boitier mort. */
    led_etat(LED_APPAIRAGE);
}

bool appairage_fenetre_ouverte(void)
{
    if (s_fenetre_fin_ms == 0) {
        return false;
    }
    if (maintenant_ms() >= s_fenetre_fin_ms) {
        s_fenetre_fin_ms = 0;
        ESP_LOGI(TAG, "fenetre d'appairage expiree");
        led_etat(LED_RESEAU_OK);
        return false;
    }
    return true;
}

int appairage_secondes_restantes(void)
{
    if (!appairage_fenetre_ouverte()) {
        return 0;
    }
    int64_t reste = s_fenetre_fin_ms - maintenant_ms();
    return (int)(reste / 1000);
}

void appairage_fermer_fenetre(void)
{
    s_fenetre_fin_ms = 0;
    led_etat(LED_RESEAU_OK);
}

/* Tache de fond : attend un appui LONG sur le bouton du maitre et ouvre la
   fenetre. Appui long et non double : appairer est une action deliberee,
   distincte de « je veux reconfigurer le Wi-Fi ». */
static void tache_appairage(void *arg)
{
    (void)arg;
    for (;;) {
        /* Attente BORNEE a 2 s, puis on repasse verifier la fenetre.
         *
         * L'expiration est paresseuse : elle n'a lieu que si quelqu'un appelle
         * appairage_fenetre_ouverte(). Sans ce reveil periodique, la fenetre
         * restait ouverte -- et la LED bleue allumee -- jusqu'a la prochaine
         * requete HTTP, c'est-a-dire peut-etre jamais. Une autorisation qui
         * n'expire pas sans temoin est exactement ce qu'il faut eviter. */
        if (bouton_attendre_long(APPAIRAGE_APPUI_MS, 2000)) {
            appairage_ouvrir_fenetre();
        }
        (void)appairage_fenetre_ouverte();
    }
}

esp_err_t appairage_demarrer(void)
{
    /* Pile de 3072 o : la tache ne fait qu'attendre une broche et ecrire une
       variable. Une pile plus grosse gaspillerait de la RAM en permanence pour
       une tache qui ne travaille qu'une fois par installation. */
    BaseType_t ok = xTaskCreate(tache_appairage, "appairage", 3072, NULL, 2, NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "pret : appui LONG sur le bouton du maitre pour appairer un pot");
    return ESP_OK;
}
