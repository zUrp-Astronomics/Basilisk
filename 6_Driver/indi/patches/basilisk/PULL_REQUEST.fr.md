# Pinefeat CEF : jeu étendu optionnel pour le contrôleur d'objectifs E-mount Basilisk

[English](PULL_REQUEST.md)

**Date** : 2026-10-19
**Dernière révision** : 2026-10-23
**Statut** : prêt — description de la pull request de `patches/basilisk/` pour indilib/indi, non soumise (l'auteur
contactera Pinefeat d'abord) ; elle s'applique après celle de `patches/fixes/` ; le titre ci-dessus est celui de la
PR, son corps est tout ce qui suit le trait
**Référencé par** : `6_Driver/indi/README.md`

---

La carte Basilisk (zUrp Astronomics, matériel libre) pilote un objectif Sony E-mount depuis un PC, surtout comme focuser pour
l'astrophotographie. Elle sert le protocole Pinefeat CEF sur `v f r e a d s c` : le driver Pinefeat fait donc déjà sa mise au point
tel quel. Cette modification permet au même driver d'utiliser ce que la carte sert au-delà, comme **jeu étendu optionnel** : il n'est
activé que pour un contrôleur qui l'annonce, et un adaptateur Pinefeat reçoit le driver comme avant. Elle s'applique par-dessus
la série de correctifs Pinefeat CEF (PR #…), et garde la version du driver que fixe cette série, 1.2.

## Ce qu'elle ajoute

À la connexion, après `v`, le driver envoie `t`. Un adaptateur Pinefeat répond `er`. Un contrôleur dont la réponse porte
le jeton `ext=1` reçoit :

| Propriété | Lettres | Quoi |
|---|---|---|
| `APERTURE` (`FNUMBER`, RO) | `o` | le nombre f courant, lu une fois par seconde à l'arrêt ; suit la bague propre de l'objectif |
| `FOCUS_ABORT_MOTION` | `q` | l'abandon standard (`FOCUSER_CAN_ABORT`, fixé à la connexion) |
| `FOCUS_MARK` (RO), `FOCUS_MARK_CTL` | `j`, `js` `jg` `jx` | une position de mise au point stockée dans la carte : la lire, la poser ici, y aller, l'effacer |
| `LED_BRIGHTNESS` (Options) | `k` | la LED d'état, 0-100 % ; la carte n'en garde aucune, elle est donc enregistrée dans la configuration et envoyée à chaque connexion |
| `LENS_REBOOT` | `b` | redémarrer l'objectif |
| `LENS_INFO` (`LENS_NAME`, RO) | `i` | le nom de l'objectif |
| `FOCUS_TEMPERATURE`, `FOCUS_HUMIDITY`, `FOCUS_DEW_POINT` (RO) | `z` | le capteur de la carte, lu une fois par seconde, y compris pendant que le focuser bouge ; chaque propriété n'existe que tant que la carte rapporte sa valeur, pour qu'Ekos ne prenne jamais une température inconnue pour une température fraîche |
| `BOARD_RESTART` (`CAUSE`, RO, Info) | `x` | la cause du dernier redémarrage de la carte ; un plantage, un watchdog, l'alimentation ou une cause inconnue est logué comme avertissement, une fois par redémarrage, à la connexion et pendant la connexion (ci-dessous) |
| fin d'un déplacement | `g` | Ok, Idle s'il est abandonné, Alert s'il cale ou si l'arrêt n'est pas confirmé |
| plage de position, `CALIBRATE` | `r` | les deux bornes de `r` sont la plage de la position et de `FOCUS_MAX`, à chaque lecture ; `CALIBRATE` les relit, sans `c` et sans Busy : les bornes de la carte sont celles de l'objectif lui-même, il n'y a rien à calibrer |

La carte peut redémarrer pendant que le port reste ouvert, et après un plantage ou un watchdog elle reprend son objectif, donc la mise au point
bouge : `x` répond la cause et le temps écoulé depuis le redémarrage, qui repart de 0 à chacun, pour que deux redémarrages de
même cause diffèrent, si rapprochés soient-ils. Une réponse est un nouveau redémarrage quand sa cause diffère de la précédente, ou quand son
temps est inférieur à ce qu'il peut être sans redémarrage : le précédent, plus le temps de l'hôte entre l'arrivée de cette réponse et l'envoi de cette
commande (la carte lit son horloge entre la commande et sa réponse, quel que soit le retard de l'une ou de l'autre), moins
10 ms et 0,1 % de ce temps (la carte tronque à la ms, et les deux horloges ne vont pas tout à fait à la même vitesse). Il
est lu à la connexion, puis une fois par seconde, y compris pendant que le focuser bouge : la carte se rapporte en mouvement pendant qu'elle
reprend, et l'avertissement vient pendant ce temps, pas après.

Tout Busy que le jeu fixe prend fin une fois que `e` rapporte le focuser à l'arrêt. Sans `ext=1`, aucune propriété du jeu n'est définie
et aucune de ses lettres n'est envoyée, même quand un client écrit une de ses propriétés par son nom : libindi 2 refuse une propriété
que le driver n'a pas définie avant que le driver la voie, comme il le fait sans cette modification.

## Ce que voit un adaptateur Pinefeat

Avant que `t` réponde, le driver ne peut pas savoir à quel contrôleur il parle : trois choses s'appliquent donc à tout contrôleur :

- un `t` par connexion, auquel un adaptateur Pinefeat répond `er` ;
- une ligne qui commence par `*` n'est jamais une réponse : elle est sautée jusqu'à sa fin de ligne (le log de débogage de la carte, quand sa
  page de banc l'a laissé actif). Aucune réponse Pinefeat ne commence par `*` ;
- à `v`, seule une ligne de la forme d'une version (`<majeur>.<mineur>`, ce que `readFirmwareVersion()` lit déjà) est la
  réponse : ouvrir le port peut redémarrer la carte, et les lignes de sa ROM arrivent après `v`. Un adaptateur Pinefeat répond à
  `v` par sa version.

Les deux sauts sont lus dans l'échéance de la réponse, que fixe la série de correctifs : une commande échoue `CEF_TIMEOUT` après
son envoi, quoi que le contrôleur continue d'envoyer, des lignes ou une ligne qui ne finit jamais.

**Un comportement change bien pour tout contrôleur** : une réponse à `v` qui n'est pas de la forme `<majeur>.<mineur>` (par exemple
`abc`) était prise pour la version, avec un mineur lu à 0, et le contrôleur se connectait ; avec cette modification, elle est
sautée comme une ligne de ROM, les trois essais de la poignée de main s'épuisent, et le contrôleur n'est pas détecté. Nous ne connaissons aucun
firmware Pinefeat qui réponde ainsi : le driver analyse déjà la réponse avec `%d.%d` pour décider s'il lit `r`.
S'il en existe un, c'est cette modification qu'il faut discuter.

## Comment c'est vérifié

- Compilé contre libindi 2.2.5 (le PPA d'INDI, Ubuntu 26.04), avec `-Wall -Wextra` : aucun avertissement ; les lignes touchées passent
  `astyle` avec les options d'INDI.
- Le binaire du driver lancé seul, piloté en XML INDI sur son entrée et sa sortie standard, contre de faux contrôleurs
  sur un pty :
  - un faux adaptateur Pinefeat : les mêmes contrôles passent avec et sans cette modification (connexion à plusieurs versions de
    firmware, déplacements, vitesse, ouverture, `CALIBRATE`, et les correctifs de la série précédente) ; aucune propriété du jeu n'est
    définie et aucune de ses lettres n'est envoyée, `t` une fois par connexion ; une réponse `abc` à `v` se connecte sans cette modification
    et n'est pas détectée avec elle (ci-dessus) ;
  - une fausse carte Basilisk : la connexion à travers un redémarrage (des lignes de ROM à la place de la première réponse à `v`) avec le
    log actif, une ligne de log coupée autour d'une commande ; le jeu défini ; les bornes de `r` et `CALIBRATE` ; la fin des déplacements absolus
    et relatifs (`ok`, `stall`, `aborted`, puis `unconfirmed`), sur les deux propriétés de position ; un déplacement dont la
    position ne peut pas être lue à sa fin, et un redémarrage de l'objectif après lequel elle ne peut pas l'être, tous deux en Alert ; la marque, la LED (enregistrée dans la
    configuration et renvoyée à une nouvelle carte à la connexion suivante), le redémarrage de l'objectif ;
    `o`, `i`, `z` et ses formes inconnues, et `z` nouveau puis inconnu pendant un déplacement de 10 s, chacun en moins de 2 s ; chaque cause de redémarrage
    à la connexion, un avertissement pour les six qui ne sont pas normales seulement, et de nouveau à une nouvelle connexion à une carte
    qui n'a pas redémarré depuis ; un redémarrage avec le port ouvert, puis une reprise de 4 s : l'avertissement en moins de 3 s, pendant celle-ci,
    une fois, et de nouveau pour un second redémarrage de même cause ; deux redémarrages de même cause à une seconde d'écart (`panic 300`,
    puis `panic 900`), un avertissement chacun ; 30 s sans redémarrage, chaque réponse retardée au hasard jusqu'à 0,4 s, aucun avertissement ;
    des lignes sans fin, des lignes qui ne sont pas des versions à `v` sans fin et une ligne de log qui ne finit jamais, chaque commande échouant dans
    `CEF_TIMEOUT` (plus une marge pour que l'erreur parvienne au test) ; puis un adaptateur Pinefeat sur le même driver, sans
    le jeu et avec la plage d'origine.
- Non vérifié sur un adaptateur Pinefeat : nous n'en avons pas.

## Ce que cela ne change pas

- Rien de ce que reçoit un adaptateur Pinefeat, hormis les trois points ci-dessus et la réponse à `v` qui n'est pas une version.
- La règle qui ne lit `r` qu'à partir du mineur 3 du firmware : la carte rapporte sa version telle qu'elle est ; une carte sous le mineur 3
  perd aussi les bornes.
- Le nom du driver, le nom du périphérique et l'exécutable.
