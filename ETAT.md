# Où en est Drizzle

Une page, mise à jour à chaque étape. Si elle contredit le code, le code a
raison — alors corriger cette page.

## Le projet en une phrase

Un boîtier maître qui arrose tout seul des pots, sans Internet ni cloud :
l'utilisateur dit seulement **quelle plante** il a, le système choisit les
seuils et décide quand arroser.

## Ce qui marche aujourd'hui (vérifié sur les cartes)

| Fonction | État | Preuve |
|---|---|---|
| Le maître démarre, crée son réseau Wi-Fi, se connecte à la box | **marche** | sa page web répond |
| Interface web (liste des pots, choix de l'espèce) | **marche** | page servie par le maître |
| Mesure d'humidité sur le pot | **marche** | valeurs reçues par le maître |
| Catalogue d'espèces : recherche + ajout | **marche** | 40 espèces depuis GitHub, fiche correcte |
| Un pot ajouté garde ses seuils après coupure de courant | **écrit, pas testé** | `pots.c`, NVS |
| Appairage d'un pot neuf (mot de passe MQTT) | **écrit, jamais réussi** | le pot est refusé par le broker |
| Commande de la pompe | **impossible** | MOSFET pas encore monté |

## Ce qui bloque, dans l'ordre

1. **Le pot n'est pas appairé.** Il frappe au broker toutes les 6 s et se fait
   refuser : il n'a pas le mot de passe. Il faut un geste physique :
   **3 s sur le bouton du maître, puis 3 s sur le bouton du pot.** Rien ne
   peut avancer sans ça — ni l'arrosage, ni l'ajout d'espèce à un pot.
2. **La pompe n'est pas branchée.** Le MOSFET IRLZ44N n'est pas en main. Tout
   le reste (mesure, décision, historique) tourne sans lui.
3. Le point sec de la sonde n'est pas mesuré : les pourcentages restent
   relatifs tant que la calibration 2 points n'est pas faite.

## Prochaine action, une seule

Appairer le pot (geste 1 ci-dessus). Ensuite, dans l'ordre : il apparaît dans
l'interface → on lui ajoute une espèce → on redémarre le maître → on vérifie
que la plante et ses seuils sont revenus.

## Ce qu'il ne faut pas faire

- **Ne jamais flasher COM5** (CH340) : ce n'est pas une carte Drizzle.
- Ne pas remettre de mot de passe en dur dans le code : tout est généré et
  stocké en NVS. C'est ce qui permet de publier le dépôt.
- Ne pas faire attendre une requête HTTP le temps d'un téléchargement TLS :
  le navigateur abandonne avant la fin.

## Repères

- Maître : COM4, réseau `Drizzle-A1B2C3` (le vrai nom et l'adresse s'affichent sur
  le port série ; le suffixe vient de la MAC, il est donc propre à chaque carte)
- Pot : COM3, réseau `Drizzle-A1B2C3`
- Tests sans matériel : `tests/host/run.bat` (64 tests)
- Dépôt public : `github.com/remington2002/Drizzle`
