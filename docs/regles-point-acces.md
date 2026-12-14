# Règles du mode point d'accès — configuration Wi-Fi

Référence du comportement du maître quand l'utilisateur ouvre le SSID de
configuration. Toute modification du code doit s'y conformer ; tout cas non listé
doit être ajouté ici **avant** d'être codé.

## Principes

1. **Le boîtier ne doit jamais devenir injoignable.** Un objet qu'on ne peut plus
   configurer est un retour SAV.
2. **Rien ne s'ouvre sans le bouton.** C'est la seule preuve d'identité qu'on ne
   peut pas voler par le réseau.
3. **L'AP ne se ferme que sur un verdict clair** : validation réussie, ou échec
   définitif après 3 essais. Il ne se ferme pas « parce que le temps a passé »
   une fois quelqu'un connecté.

---

## Tableau — 39 cas

| # | Situation | Comportement | Motif |
|---|---|---|---|
| **A. OUVERTURE** | | | |
| 1 | Deux appuis courts sur BOOT, boîtier en marche | SSID `Drizzle-XXXXXX` ouvert, **sans mot de passe** | Un seul geste, aucun code à retenir |
| 2 | Double appui alors que l'AP est déjà ouvert | Rien ne change ; le chrono ne repart pas de zéro | Pas de prolongation par accident |
| 3 | Double appui pendant que quelqu'un est connecté | **Refusé** | On ne coupe pas une session en cours |
| 4 | Double appui pendant un flash / OTA | **Refusé** | Pas de radio pendant une écriture de flash |
| 5 | Double appui **pendant le démarrage** (avant que la tâche écoute) | L'AP **s'ouvre quand même** (gestes mémorisés dès l'init) | Sinon une fenêtre morte au boot déroute l'utilisateur |
| 6 | Appui long (3 s) | **Supprimé.** Reconfigurer se fait par le double appui ; valider un nouveau réseau écrase l'ancien | Geste redondant, et destructif sans confirmation |
| **B. DURÉE DE VIE** | | | |
| 7 | Aucun client ne se connecte en **120 s** | **AP fermé.** Il faut réappuyer | Limiter l'exposition quand personne ne vient |
| 8 | Un client se connecte | **Chrono arrêté. AP ouvert tant qu'il est là**, sans limite | Trouver et taper un mot de passe prend du temps |
| 9 | Le client se déconnecte | **Grâce de 60 s**, puis fermeture | Une veille ou un hoquet Wi-Fi ne doit pas coûter la session |
| 10 | Le client revient pendant la grâce | Chrono arrêté de nouveau | — |
| 11 | L'utilisateur **ferme l'onglet** sans valider | Traité comme une déconnexion : **grâce de 60 s**, puis fermeture | Il a peut-être juste changé d'app |
| 12 | Le client est connecté mais **n'a rien validé** (écran d'accueil) | AP **reste ouvert**. Aucun délai d'inactivité applicatif en v1 | Un client connecté = quelqu'un est présent |
| 13 | L'utilisateur appuie **« Terminer »** dans l'UI | **Fermeture immédiate**, sans grâce | Il a fini |
| **C. UN SEUL CLIENT** | | | |
| 14 | Un **second appareil** tente pendant la session | **Refusé.** Un client maximum, sans exception | Pas de partage de la page de config |
| 15 | Le premier client part, un autre arrive **pendant la grâce** | **Accepté** : la place est libre | Aucune MAC mémorisée |
| 16 | Le même appareil se reconnecte | Traité comme n'importe quel client | Simple, pas d'état à maintenir |
| 17 | Le client reste connecté **après** la fermeture de l'AP | Déconnexion brutale imposée par la coupure de l'AP | L'AP est éteint, il n'y a plus rien à servir |
| **D. LE WI-FI MAISON** | | | |
| 18 | Le Wi-Fi maison devient joignable **pendant** la session | **On ne bascule pas.** L'AP reste ouvert jusqu'au verdict | L'utilisateur a ouvert ce mode *pour* configurer |
| 19 | L'utilisateur valide ses identifiants | **Test de connexion**, puis message clair, puis bascule et fermeture de l'AP | Il doit savoir que ça a marché |
| 20 | **Mot de passe faux** | Message « mot de passe refusé », retour au formulaire, **AP toujours ouvert** | Sinon le boîtier est brique |
| 21 | **3 échecs consécutifs** | **AP fermé.** Il faut **réappuyer sur le bouton** | Bloque une attaque par force brute |
| 22 | Le SSID maison est **en 5 GHz** (le C6 ne le voit pas) | **Le test échoue** et le dit. L'utilisateur choisit un autre réseau | Le test tranche, pas la liste |
| 23 | Le SSID maison est **masqué** | Saisie manuelle du nom ; **le test valide** comme pour un réseau visible | Idem : c'est le test qui juge |
| 24 | Mot de passe contenant `&`, `%`, espaces, accents | Accepté : encodage systématique du formulaire | Un encodage naïf couperait le mot de passe |
| 25 | Le boîtier ne retrouve pas le Wi-Fi **au démarrage suivant** (box en cours de boot, DHCP lent) | **Nouvelle tentative** (3 essais espacés, ~60 s) ; **si toujours rien, l'AP se rouvre seul** | Sans ça, un DHCP lent brique le boîtier |
| 26 | Le Wi-Fi maison a **changé** (nouvelle box) | Traité comme le cas 25 : l'AP se rouvre après échec, l'utilisateur reconfigure | — |
| **E. ROBUSTESSE** | | | |
| 27 | Redémarrage pendant la session, **Wi-Fi déjà configuré et joignable** | L'AP **ne se rouvre pas** ; démarrage normal | Configurer est un geste délibéré |
| 28 | Démarrage **sans Wi-Fi configuré** (boîtier neuf) | **Attente du bouton.** Aucun SSID émis avant l'appui | Un boîtier neuf ne diffuse rien |
| 29 | Coupure de courant au milieu de la saisie | Aucun identifiant écrit ; repart en cas 27 ou 28 | On n'écrit en NVS qu'après validation réussie |
| 30 | Page de config rechargée après fermeture | Erreur réseau du navigateur | Normal : le SSID n'existe plus |
| 31 | Téléphone en **veille**, écran éteint | Traité comme une déconnexion → grâce de 60 s | — |
| 32 | Deux navigateurs sur **le même téléphone** | Une seule connexion physique, deux onglets | Rien à gérer |
| 33 | Le boîtier **plante** pendant la session (chien de garde) | Redémarre ; l'AP ne se rouvre pas si le Wi-Fi est bon (cas 27), sinon cas 28 ou 25 | — |
| **F. ASSUMÉ — NON PROTÉGÉ** | | | |
| 34 | Quelqu'un **martèle le bouton** pour rouvrir l'AP | **Aucune limite** (choix utilisateur) | Un AP ouvert ne donne accès qu'à un formulaire Wi-Fi |
| 35 | Le SSID ouvert est **visible par les voisins** | **Assumé.** Le double appui exige d'être devant le boîtier | La fenêtre de 120 s limite l'exposition |
| 36 | Un inconnu se connecte **avant** le propriétaire | **Assumé.** Il ne peut que saisir un Wi-Fi ; le propriétaire rouvre et recommence | — |
| 37 | Écoute du trafic **une fois appairé** | **Hors périmètre v1** (nécessiterait MQTT sur TLS) | Sans impact en usage domestique |
| 38 | Quelqu'un connaît le nom `Drizzle-XXXXXX` | **Sans effet** : c'est le bouton qui ouvre, pas le nom | — |
| 39 | Deux boîtiers **allumés côte à côte** | Sans risque : la fin de MAC les distingue (`Drizzle-A3F2` / `Drizzle-7B1C`) | Cas examiné, écarté |

---

## Parcours nominal — première configuration

```
Démarrage
  └─ Wi-Fi non configuré
       └─ ATTENTE : appuyer sur le bouton          (aucun SSID émis)
            └─ Bouton pressé
                 └─ AP `Drizzle-XXXXXX` ouvert, sans mot de passe
                      └─ Client se connecte         (chrono 120 s arrêté)
                           └─ Saisie du Wi-Fi de la maison
                                └─ Test de la connexion
                                     ├─ OK    → « connecté » → bascule → AP fermé
                                     └─ ÉCHEC → « mot de passe refusé » → retour à la saisie
                                                (AP ouvert ; 3 échecs = fermeture)
```

Point d'attention : entre le démarrage et l'appui, **le boîtier est invisible**
sur le réseau — ni Wi-Fi, ni AP. C'est voulu, mais l'appui doit être évident à
trouver (LED ou notice).

---

## Décisions de référence

| Sujet | Valeur | Origine |
|---|---|---|
| Fenêtre d'attente sans client | **120 s** | Utilisateur |
| Grâce après déconnexion | **60 s** | Utilisateur |
| Clients simultanés | **1** | Utilisateur |
| Mot de passe du SSID | **aucun** | Utilisateur |
| Bascule automatique pendant la session | **non** | Utilisateur |
| Essais de mot de passe avant fermeture | **3** | Utilisateur |
| Anti-martelage du bouton | **aucun** | Utilisateur |
| Geste d'ouverture | **2 appuis courts** | Utilisateur |
| Geste de réinitialisation | **aucun** (supprimé) | Utilisateur |
| Fermeture de l'AP | **sur validation, ou après 3 échecs, ou 120 s sans client** | Utilisateur |
| Redémarrage après validation réussie | **AP reste fermé** | Utilisateur |

---

## Reste à trancher

| Sujet | Pourquoi ce n'est pas réglé |
|---|---|
| **Appairage des pots** | Un pot neuf doit recevoir son mot de passe MQTT. Mécanisme distinct de la config Wi-Fi, même si le bouton peut servir aux deux. |
| **Sortir le mot de passe MQTT du binaire** | **FAIT.** Le mot de passe MQTT n'est plus compilé : il est généré au premier démarrage et vit en NVS. Vérifié : `strings` sur les deux `.bin` ne le trouve plus. Le pot le reçoit à l'appairage (appui long sur les deux boutons). |
| **Code d'accès de l'interface web** | **RETIRÉ.** Il n'ajoutait aucune fonctionnalité, ne protégeait que le choix de l'espèce (la pompe n'est commandable par personne) et obligeait à recopier 16 caractères par session. L'interface s'ouvre en lecture sur le réseau local. Si le kit est un jour vendu, l'authentification est à remettre — la mécanique existe dans l'historique git. |
| **LED d'état** | Le boîtier doit signaler « appuyez sur le bouton » au démarrage sans Wi-Fi (cas 28). Sans signal, l'utilisateur ne sait pas quoi faire. |
