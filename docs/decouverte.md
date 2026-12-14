# Découverte du maître sur le réseau local

Un pot ne peut pas demander une adresse IP à son utilisateur, et une adresse
gravée dans le firmware serait fausse dès la première location DHCP expirée.
Il demande donc au réseau, et le maître répond.

## Le protocole

Port UDP **53317**, en clair, sur le réseau local.

```
pot  ──► diffusion 255.255.255.255:53317   « DRIZZLE1 qui »
maître ──► source de la sonde              « DRIZZLE1 maitre »
```

La réponse **ne contient aucune adresse** : le pot lit celle de l'expéditeur,
qui est forcément la bonne. Une adresse transportée dans un message peut être
périmée ; une adresse lue sur la trame ne peut pas l'être.

## Côté pot

À chaque démarrage :

1. **adresse mémorisée** en NVS — vérifiée par une sonde directe, 400 ms. Un
   bail DHCP peut avoir changé depuis le dernier démarrage : sans cette
   vérification, le pot resterait muet avec une adresse morte ;
2. **diffusion**, trois essais, 5 s au total — la première trame se perd
   parfois quand l'interface vient de s'associer ;
3. l'adresse est alors mémorisée, et le pot se connecte au broker.

Si le maître reste muet **60 s alors qu'il répondait au démarrage**, le pot
conclut que son adresse a changé : il l'oublie et redémarre une fois, ce qui le
fait repartir en diffusion. Un maître simplement éteint ne déclenche **aucun**
redémarrage — ce serait de la consommation pour rien.

## Côté maître

Une tache écoute sur le port et répond aux sondes. **Elle n'émet rien toute
seule** : pas d'annonce périodique, pas de réveil de la radio. Un boîtier au
repos ne produit aucun trafic.

Plafond de cinq réponses par seconde : un appareil du réseau ne peut pas faire
de ce boîtier un amplificateur de diffusion.

## Confiance

N'importe qui sur le réseau local peut répondre « c'est moi le maître ». Sans
conséquence : l'authentification MQTT reste le vrai verrou. Un imposteur ne
connaît pas le mot de passe du pot — il ne peut ni recevoir ses mesures, ni lui
faire arroser quoi que ce soit.

## Banc de test

Pour flasher un pot sans maître joignable, une adresse peut être imposée à la
compilation :

```bash
DRIZZLE_MAITRE=192.168.1.50 ./idf.bat "<projet>" build
```

Elle n'entre dans **aucun fichier du dépôt**, seulement dans le binaire local,
et ne sert qu'en dernier recours si la diffusion échoue.
