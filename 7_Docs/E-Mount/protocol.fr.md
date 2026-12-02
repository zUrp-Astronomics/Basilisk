# Le protocole Sony E-mount — référence commune

[English](protocol.md)

## 0. Ce qu'est cette référence

**Portée.** Ce document décrit ce qui circule entre un boîtier Sony E-mount et un objectif, et ce
qui décide de ce que l'objectif répond, pour tout ce qui est **commun** aux fabricants d'objectifs
que le projet a étudiés : Sony (d'après des captures), Samyang et Tamron (d'après des captures là où
il y en a, d'après une analyse statique sinon). Quelqu'un qui n'a que ce dossier doit pouvoir
réécrire le firmware côté boîtier de ce dépôt (`4_Firmware/`) à l'aide de ses contrats d'interface documentés sans jamais ouvrir un firmware d'objectif.
Il s'arrête à la monture : il dit ce que le boîtier voit sur les dix contacts et quelles entrées
déterminent les réponses de l'objectif. Il ne décrit pas l'intérieur d'un objectif (commande des
moteurs, minuteries internes, mémoires). Ce que fait un seul fabricant va dans `samyang.md` et
`tamron.md` (§ 13).

**Conventions.**

- **Offsets.** L'« offset *n* » d'un message est le *n*-ième octet **après son octet de type**, en
  partant de 0. C'est le `pl[n]` de weiziqian et la convention de notre code
  (`4_Firmware/components/session/lens_rx.c` : « offset k of a message is `msg[k + 1]` »). Les
  positions dans une trame entière s'appellent « octet de trame *n* ».
- **Tailles.** La taille d'un message (un sous-message, § 4) est donnée **octet de type compris** :
  un `0x1D` fait 5 octets, `1D` plus quatre. weiziqian compte les octets de charge utile sans
  l'octet de type (sa réponse 0x08 fait « 201 bytes », la nôtre 202).
- **Nombres.** L'hexadécimal s'écrit `0x..` ou en paires d'octets nues (`F0 0B 00`). Tout champ de
  16 bits est petit-boutiste sauf mention contraire. B→L va du boîtier à l'objectif, L→B de
  l'objectif au boîtier.

**Preuves et désaccords.** Une capture établit ce qu'a fait l'appareil nommé pendant cette session, pas ce que tout modèle ou toute révision doit faire. Le code de ce dépôt établit le comportement de Basilisk ; il n'est pas une preuve indépendante du comportement d'un objectif. L'analyse statique fournit des hypothèses d'interface propres à une version là où les observations directes manquent. Les sources publiques gardent leur propre attribution et leur propre portée.

Quand elles divergent, on conserve le désaccord (§ 11) et sa provenance. Un objectif simulé est l'implémentation d'un modèle, jamais une observation matérielle de plus. Rien dans cette référence ne corrige le code en silence.

**Preuve.** Chaque affirmation porte l'une de ces formes :

| Nature | Forme |
|---|---|
| une capture de ce dépôt (Samyang AF 135) | `` `4_Firmware/traces/<file>` line <n> `` |
| une capture de banc du projet, faite avec la carte de ce projet | `` `traces/<file>` line <n> ``, relatif à `7_Docs/E-Mount/` (publiées par le ticket de `traces.md`) |
| le code de ce dépôt | le fichier et la fonction ou la constante |
| une source publique | son URL ; une capture publique avec son URL et sa ligne |
| notre analyse statique d'un firmware d'objectif | les mots **analyse statique, non observé** |

**Base de preuves.** Captures du dépôt : Samyang AF 135 F1.8 FE, firmware 1.05, face à un firmware
antérieur de cette carte. Captures de banc : Sony FE 24-105 mm F4 G OSS (`sony.txt`, `sony-2.txt`,
`sony_boutons.txt`, `195_sony.txt`, `195_sony_boutons.txt`, `emount-bench-*.txt`) et Samyang
AF 135. Captures publiques (LexOptical, `E-Mount-Traffic-Samples`, branche `master`) : un NEX-7 avec
un Sony 28-70 mm, un Sony 55 mm, un Voigtländer 15 mm et un Zeiss Loxia 21 mm ; dans les deux
fichiers `nex7-clocks-and-sync-lines*.txt`, le boîtier est réel et l'objectif est émulé par le
firmware de LexOptical. Analyses statiques : Samyang AF 135 (firmware 1.06) et onze autres objectifs
Samyang, Tamron F051 (E 24 mm F2.8). Aucun objectif Tamron n'est passé sur le banc : tout ce qui
concerne Tamron ici est statique.

---

## 1. Couche physique

### 1.1 Contacts

Numérotés de 1 à 10 de gauche à droite, en regardant l'arrière de l'objectif. Publiés d'abord dans
le Google Doc « Sony E Mount Lens Protocol » (bostwickenator, Entropy512,
`https://docs.google.com/document/d/1iw54nzrF0bzQgLINpcP9F8Odd0N5cd7LjlwCDPTNZK0/edit`), repris par
weiziqian (`https://github.com/weiziqian/E-mount-protocol-RE`, README § 1).

| Contact | Nom | Sens | Fonction | Notre carte |
|---|---|---|---|---|
| 1 | `LENS_GND` | — | masse moteur | — |
| 2 | `LENS_POWER` | B→L | alimentation moteur : 5,0 V ou batterie non régulée (7,4 V nominal) ; la façon dont l'une ou l'autre est choisie est inconnue | rail D1, 5 V, commuté (`4_Firmware/include/bsk_phy.h`, `bsk_phy_rail()`, `BSK_RAIL_MOTOR`) |
| 3 | `LOGIC_GND` | — | masse logique | — |
| 4 | `BODY_VD_LENS` (VD) | B→L | synchro de trame : haut, brève impulsion basse une fois par trame (§ 1.3) | sortie, `PIN_BODY_VD` (`4_Firmware/components/phy/pins.h`) |
| 5 | `LOGIC_VCC` | B→L | alimentation logique, 3,15 V ; toutes les lignes de données sont en logique 3,15 V | rail D0, 3,3 V, commuté (`bsk_phy.h`, `BSK_RAIL_LOGIC`) |
| 6 | `LENS_CS_BODY` (LENS_CS) | L→B | haut pendant que l'objectif émet | entrée, `PIN_LENS_CS` |
| 7 | `RXD` | L→B | données série de l'objectif | RX de l'UART, `PIN_LENS_RXD` |
| 8 | `TXD` | B→L | données série du boîtier | TX de l'UART, `PIN_LENS_TXD` |
| 9 | `BODY_CS_LENS` (BODY_CS) | B→L | haut pendant que le boîtier émet | sortie, `PIN_BODY_CS` |
| 10 | `LENS_XDETECT` | L→B | tiré au niveau haut par le boîtier, mis à la masse par l'objectif (une bague Viltrox EF à travers 680 Ω) ; le boîtier n'alimente rien tant qu'il est haut (Google Doc) | entrée, `PIN_LENS_DETECT`, tirée au niveau haut, 0 = présent |

Aucune adaptation de niveau n'est nécessaire entre la monture et une logique 3,3 V : l'émulateur de
LexOptical branche un Teensy en direct (`https://github.com/LexOptical/E-Mount`, README, « Electrical
interface »), et notre carte fait de même (`4_Firmware/components/phy/pins.h`).

### 1.2 Ligne série

- UART **8N1, bit de poids faible en premier** (Google Doc ; README de weiziqian § « UART parameters »).
- **750 000 bauds** dès la mise sous tension (mêmes sources ; notre carte :
  `4_Firmware/components/phy/phy.c`, `BAUD`). Un passage à **1 500 000 bauds** se négocie par le
  message `0x0C` (§ 5). L'octet de début `F0` (`11110000`) permet à un récepteur de détecter le débit
  (Google Doc).

### 1.3 VD

- Une trame du protocole par période de VD. Un vrai NEX-7 pilote VD avec une période de 16 683 µs et
  une impulsion basse de 62 µs (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt`
  lignes 1-3 : fronts descendants à 7124848 et 7141531 µs, front montant à 7124910 µs). Certaines
  régions peuvent tourner à 50 Hz (Google Doc) ; l'objectif apprend la cadence par `0x0D` (§ 7.13).
- Le **front descendant** ouvre la trame : le NEX-7 cale sa paire dessus (§ 6.2), et le Samyang
  AF 135 y redémarre sa temporisation de trame (analyse statique, non observé).
- Notre carte : 60 Hz, impulsion basse de 60 µs (`4_Firmware/components/phy/phy.c`, `VD_LOW_US`,
  `bsk_phy_vd()` ; `4_Firmware/components/session/session.c`, `VD_HZ`).
- VD tourne **avant** la poignée de main : la capture du NEX-7 ci-dessus montre six périodes de VD
  (lignes 1-12) avant la première montée de BODY_CS (ligne 13) ; notre carte démarre VD, puis pilote
  ses lignes, puis fait la poignée de main (`session.c`, `on_due()`, étape `S_RAIL_MOTOR`).
- Sur le Samyang AF 135, un mouvement commandé de la mise au point ou du diaphragme ne démarre que sur
  un front descendant de VD : sans VD il ne démarre jamais (analyse statique, non observé).

### 1.4 Les deux lignes CS

- **BODY_CS** est haut pendant toute la durée de chaque trame du boîtier (Google Doc ; NEX-7 :
  `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt`
  lignes 17-23 ; notre carte : `4_Firmware/include/bsk_phy.h`, `bsk_phy_send()` : BODY_CS levé, les
  octets, BODY_CS baissé). Le Samyang AF 135 jette tout octet reçu pendant que BODY_CS est bas
  (analyse statique, non observé).
- **LENS_CS** est haut pendant que l'objectif émet. Le Samyang AF 135 attend BODY_CS bas, lève
  LENS_CS, émet, attend plus de 200 µs, puis baisse LENS_CS (analyse statique, non observé).
- **LENS_CS ne délimite pas une trame pour notre récepteur.** Le Sony FE 24-105 G baisse LENS_CS dès
  que son dernier octet part, avant que l'UART ne l'ait livré ; juger la trame au front descendant
  tronquait sa réponse à `0x01`. Notre carte accumule donc les octets, extrait une trame dès que son
  propre champ de longueur est satisfait, saute tout octet qui ne peut pas ouvrir une trame, et jette
  une trame incomplète après 20 ms de silence (`4_Firmware/components/phy/phy_common.h`, commentaire
  de réception, `RX_STALE_US` ; `phy_common.c`, `rx_next()`, `fr_scan()`).
  - *Désaccord.* Le README de weiziqian (§ « UART parameters ») dit que les données ne circulent que
    pendant que le CS correspondant est haut, avec exactement une trame par période de CS haut,
    « framing therefore needs no heuristic » ; son `docs/frame_format.md` ajoute qu'une fenêtre peut
    être plus longue ou plus courte que la trame et qu'un récepteur doit analyser selon la longueur de
    trame, bornée par les octets reçus. Le nôtre repose sur le code ci-dessus et sur le comportement
    du Sony 24-105 pour lequel il a été écrit.
- **Les deux CS hauts à la fois** : pendant la poignée de main de mise sous tension (§ 2), et pendant
  le passage à 1,5 Mbaud (README de weiziqian : les deux hauts, pas de données, environ 5 ms).
  - *Désaccord.* weiziqian dit du changement de vitesse qu'il est « the only time both are high ».
    Dans notre poignée de main, les deux sont hauts depuis la montée de LENS_CS par l'objectif jusqu'à
    la descente de BODY_CS par le boîtier, à dessein (`session.c`, étapes `S_HS_UP` à `S_HS_HOLD`), et
    le Sony 24-105 la mène à bien (`traces/195_sony.txt` ligne 8, `result=ok lens_cs_up_us=3140`) ; le
    vrai NEX-7 garde lui aussi BODY_CS haut après la montée de LENS_CS
    (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt`
    lignes 13-15, LENS_CS venant de l'émulateur).

### 1.5 XDETECT et l'alimentation de l'objectif (notre carte)

Ce sont des règles de notre carte, pas du protocole ; elles sont données parce qu'une réécriture du
boîtier en a besoin.

- XDETECT est le dernier contact établi à l'insertion et le premier rompu au retrait ; pendant que
  l'objectif glisse, les autres contacts touchent les plots voisins. Une chute de XDETECT de plus de
  2 ms coupe les deux rails et met d'un coup TXD, BODY_CS et VD au repos ; une insertion compte après
  300 ms de contact stable (`4_Firmware/include/bsk_phy.h`, le commentaire du verrou de XDETECT ;
  `4_Firmware/components/phy/phy_common.h`, `D2_DROP_US`, `D2_DEBOUNCE_US`).
- Au repos, les lignes sont en haute impédance et tirées au niveau bas : une ligne tenue haute face à
  un objectif non alimenté l'alimente à travers ses diodes de protection. Les lignes ne sont pilotées
  qu'une fois les deux rails montés : rail logique, 50 ms, rail moteur, 50 ms (`bsk_phy.h`,
  `bsk_phy_lines()` ; `session.c`, `RAIL_MS`).

---

## 2. Poignée de main de mise sous tension

La poignée de main ouvre le port série de l'objectif. Avant elle, un objectif qu'on vient
d'alimenter n'entend rien.

**Ce que fait l'objectif** (Samyang AF 135 ; analyse statique, non observé) :

| Étape | Objectif |
|---|---|
| 1 | attend BODY_CS haut |
| 2 | BODY_CS toujours haut après plus de 1 ms : lève LENS_CS, puis une autre ligne de sortie |
| 3 | attend qu'une de ses lignes d'entrée soit haute pendant plus de 1 ms, puis ouvre son UART à 750 000 bauds |
| 4 | attend BODY_CS bas pendant plus de 1 ms |
| 5 | baisse LENS_CS : le lien est établi, tout message connu est désormais servi (§ 6.1) |

« Plus de 1 ms » se compte sur un tick de 1 ms, soit 1 à 2 ms en temps réel. Quels contacts de la
monture sont la ligne de sortie et la ligne d'entrée supplémentaires des étapes 2 et 3 n'est pas
établi ; notre carte tient TXD à son niveau haut de repos dès avant la poignée de main (`session.c`,
étape `S_RAIL_MOTOR`, qui route TXD vers l'UART avant la première trame). Une étape qui ne progresse
pas revient à l'étape 1 après 10 ms (`session.c`, commentaire de `HS_LOW_MS`).

**Ce que fait notre carte** (`4_Firmware/components/session/session.c`, `on_due()`, constantes
`HS_LOW_MS` = 15, `HS_HOLD_MS` = 3, paramètre `handshake_ms` = 500) :

| Étape | Boîtier |
|---|---|
| 1 | rails montés (§ 1.5), VD démarré, lignes pilotées : TXD haut au repos, BODY_CS bas, pendant 15 ms |
| 2 | BODY_CS haut ; LENS_CS attendu haut, 500 ms au plus (déjà haut, cela compte) |
| 3 | LENS_CS haut : 3 ms, puis BODY_CS bas ; LENS_CS attendu bas, 500 ms au plus |
| 4 | le `0x01` (§ 7.1) dans la milliseconde environ |

Un délai manqué à l'étape 2 ou 3 n'est pas un échec : la carte envoie le `0x01` quand même et la
réponse tranche.

**Temps observés.**

- Sony FE 24-105 G sur notre carte : LENS_CS monte 3140 µs et 9049 µs après BODY_CS
  (`traces/195_sony.txt` ligne 8, `traces/sony.txt` ligne 8).
- NEX-7 (boîtier réel, objectif émulé) : BODY_CS monte à 7208717 µs, LENS_CS 1000 µs plus tard,
  BODY_CS descend 5234 µs après sa montée, LENS_CS descend 317 µs plus tard, et la première trame
  (BODY_CS de nouveau haut) commence 4888 µs après cela
  (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt`
  lignes 13-17).

**Un objectif resté alimenté** pendant que le boîtier redémarrait ne refait pas la poignée de main :
le Samyang AF 135 ne lève jamais LENS_CS, et répond au `0x01` tout de même
(`4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 7-9). Un Sony FE 24-105 G resté alimenté tient
LENS_CS haut avant la poignée de main (`4_Firmware/include/bsk_phy.h`, `bsk_phy_lens_cs()`) ; c'est
pourquoi notre carte lit le niveau de LENS_CS, pas seulement ses fronts. Rien dans le firmware Samyang
ou Tamron ne ramène l'objectif à la poignée de main face à un boîtier muet (analyse statique, non
observé).

**Après une mise en veille** (`0x16`, § 7.15), un objectif Samyang rejoue la même poignée de main, à
la vitesse négociée auparavant (analyse statique, non observé).

---

## 3. La trame

### 3.1 Disposition

| Octet de trame | Champ | Valeur |
|---|---|---|
| 0 | début | `F0` |
| 1-2 | longueur | u16, longueur **totale** de la trame, octets de début et de fin compris = charge utile + 8 |
| 3 | classe | 1, 2 ou 3 (§ 3.3) |
| 4 | séquence | § 3.4 |
| 5 … L−4 | charge utile | un ou plusieurs messages, chacun `[type][fixed number of bytes]` (§ 4) |
| L−3 … L−2 | somme de contrôle | u16, somme modulo 65536 des octets de trame 1 à L−4 (longueur, classe, séquence, charge utile) ; `F0` et `55` exclus |
| L−1 | fin | `55` |

Sources : le code (`4_Firmware/components/phy/phy_common.c`, `fr_encode()`, `fr_sum()`,
`fr_decode()` ; `4_Firmware/include/bsk_phy.h`, `BSK_FRAME_OVERHEAD`) ; le Google Doc et le
`https://github.com/weiziqian/E-mount-protocol-RE/blob/main/docs/frame_format.md` de weiziqian (somme
de contrôle vérifiée sur 3 393 trames). Toute trame citée dans ce document a une somme de contrôle
correcte.

**Exemple détaillé**, l'échange `0x0B` :
`F0 0B 00 02 00 0B 60 00 78 00 55`
(`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 21 ;
`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 15).
Longueur `0x000B` = 11 = 3 + 8. Somme de contrôle `0B + 00 + 02 + 00 + 0B + 60 + 00` = `0x0078`.

### 3.2 Limites de longueur et trames invalides

- Plus petite trame : 9 octets, un message d'un octet (`phy_common.c`, `fr_decode()`).
- **Les trames boîtier → objectif restent sous 256 octets.** Le Samyang AF 135 jette toute trame reçue
  dont l'octet haut de la longueur n'est pas nul (analyse statique, non observé). Notre carte
  n'envoie jamais plus de 255 octets et rejette toute trame reçue de plus de 255 (`bsk_phy.h`,
  `BSK_FRAME_MAX`) ; la plus longue réponse qu'elle demande est le `0x08`, 202 + 8 = 210 octets.
- **Les trames objectif → boîtier peuvent être plus longues** : la réponse Samyang au `0x3B` fait
  492 octets de message (analyse statique, non observé). Notre carte n'en demande aucune.
- **Bourrage.** Un Sony a9 II cadence 32 octets dans chaque fenêtre boîtier de la boucle, quelle que
  soit la trame qu'elle contient (weiziqian, `docs/frame_format.md`) ; les octets après le `55` sont à
  ignorer (Google Doc).
- **Une trame invalide** (début, fin, somme de contrôle, classe) :
  - Samyang AF 135 : jetée en silence ; il ne se resynchronise qu'après la longueur annoncée, si bien
    qu'un octet parasite pris pour `F0` peut avaler la trame suivante (analyse statique, non observé) ;
  - Tamron F051 : répond un `0x02` (§ 7.2) (analyse statique, non observé) ;
  - Sony FE 24-105 G : répond `02 FF FF 01 00 00 00 00` ou `02 FF FF 02 00 00 00 00` en classe 2
    (`traces/emount-bench-2026-09-28T17-45-01-034Z.txt` lignes 64 et 67) ;
  - notre carte : les octets rejetés sont remontés comme une erreur `E_FRAMING`, pour le journal ;
    pas de réponse (`phy_common.c`, `rx_next()` ; `4_Firmware/include/bsk_phy.h`, `bsk_phy_raw_t`).

### 3.3 Classes

| Classe | Transporte | Preuve |
|---|---|---|
| 1 | la boucle : `0x03`, `0x04` et ce qui est accolé au `0x04` (B→L) ; `0x05`, `0x06` et ce qui est accolé au `0x06` (L→B). Notre carte envoie aussi un `0x1C` seul en classe 1 | public : `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 28-31 ; notre carte : `4_Firmware/components/txn/txn.c`, `bsk_txn_send()`, `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 114 |
| 2 | requête et réponse : les messages d'init, `0x0A`, `0x10`, `0x16`, et toute requête de notre carte | `4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 8-39 ; `traces/sony.txt` lignes 10-32 ; `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 15-24 et 462-465 ; `txn.c`, `request_out()` |
| 3 | L→B seulement : dans les tables d'émission des deux fabricants, `0x02` (8 octets), `0x17` (3), `0x3A` (24) et `0x3B` (492). Jamais vue sur une trace ici | analyse statique, non observé |

- Une réponse Samyang prend la classe de l'entrée de son premier message dans la table d'émission de
  l'objectif (analyse statique, non observé). Le Sony FE 24-105 G envoie son `0x02` en classe 2
  (`traces/emount-bench-2026-09-28T17-45-01-034Z.txt` ligne 64) ; le Tamron F051 l'envoie en classe 3
  (analyse statique, non observé).
- Les récepteurs acceptent les classes 1 à 3 : le Samyang AF 135 (analyse statique, non observé) et
  notre carte (`phy_common.c`, `fr_decode()`).
- *Désaccord.* weiziqian, `docs/frame_format.md` § « Class byte » : seulement `0x01` et `0x02`,
  CERTAIN. Le Google Doc liste « ?? 0x03 ». Le nôtre est seulement statique.

### 3.4 Numéros de séquence

- **Les trames de requête/réponse d'un vrai boîtier portent la séquence 0** : NEX-7
  (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt`
  lignes 15-23 et 462-464) ; weiziqian `docs/frame_format.md`. **Les réponses de l'objectif portent 0**
  (`traces/sony.txt` lignes 11-32 ; `4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 9-39). Un
  objectif Samyang remet son propre compte à 0 chaque fois qu'il envoie une trame de classe 2 ou 3
  (analyse statique, non observé).
- **Notre carte** tient un seul compteur pour tout ce qu'elle envoie, avancé après chaque trame
  envoyée (une fois par paire de la boucle), qui reboucle de `0xEF` à 0
  (`4_Firmware/components/txn/txn.c`, `seq_advance()`). Ses trames d'init portent donc des numéros
  non nuls (`traces/sony.txt` ligne 10 : `25` ; ligne 12 : `26`). Les objectifs y répondent
  (`traces/sony.txt` lignes 11-32) ; le Samyang AF 135 ne vérifie pas le numéro du boîtier (analyse
  statique, non observé). Contesté, § 11.
- **Dans la boucle**, le `0x03` et le `0x04` d'un même VD partagent un numéro (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 28-29, tous deux
  `2A` ; `txn.c`, `pair_due()`). Le `0x05` et le `0x06` de l'objectif portent le numéro du dernier
  `0x03` reçu plus un par VD (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 28-31 : boîtier `2A`, objectif `2B` ; Google Doc : « the lens will
  always report the last seen sequence number plus 1 » ; sur le Samyang AF 135, le numéro de chaque
  `0x03` est recopié et avancé à chaque VD, analyse statique, non observé).
- **Rebouclage.** L'objectif passe de `0xEF` à `0x00`
  (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-55mm-init.txt`
  lignes 738 et 742). Le boîtier NEX-7 passe de `0xEF` à `0x80`, compte de `0x80` à `0x8F`, puis
  repart à `0x00` (même fichier, lignes 740, 744, 804 et 808 ; le même motif dans
  `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-voigtlander-15mm-4.5-30cm-to-inf.txt` lignes 405 et 469) ; ce que
  signifie la plage `0x80`-`0x8F` est inconnu. Notre carte reboucle `0xEF` → `0x00` (`seq_advance()`).
  - *Désaccord.* weiziqian, `docs/frame_format.md` § « Sequence byte » : « increments by 1 per cycle,
    wrapping at 256 ». Le Google Doc : « the sequence count appears to reset after 0xEF ». Les traces
    ci-dessus donnent raison au Google Doc pour l'objectif et montrent un troisième comportement pour
    le boîtier NEX-7.
- Le Tamron F051 passe le numéro de chaque trame de classe 1 à sa couche de liaison ; ce qu'il en
  fait est inconnu (analyse statique, non observé).

---

## 4. Les messages dans une trame

Une charge utile est une suite de messages. Chaque message est un octet de type suivi d'un nombre
d'octets fixé par le type ; rien dans la trame ne donne la taille de chaque message. Le récepteur
parcourt la charge utile avec une table des tailles (Samyang AF 135 et Tamron F051, dont les tailles
en réception sont identiques pour tout type que les deux implémentent ; analyse statique, non
observé). Conséquences :

- un message de mauvaise taille décale tout ce qui le suit : les octets suivants sont lus comme des
  types. Le Tamron F051 répond alors un `0x02` code 4 ; le Samyang AF 135 avance jusqu'à ce que son
  compte égale exactement la longueur de la trame, et un type dont il n'a pas la taille (0x00, 0x02,
  0x05, 0x06, et d'autres) le fait boucler sans fin, muet jusqu'à ce qu'on coupe son alimentation
  (analyse statique, non observé) ;
- notre carte n'envoie une trame que si ses messages pavent exactement la charge utile avec les
  tailles de sa liste blanche (`4_Firmware/components/bench_core/bench_core.c`, `allowed()`,
  `listed_size()`) ;
- notre carte ne pave pas les trames reçues : elle lit le type du premier message et des offsets
  fixes (`4_Firmware/components/session/lens_rx.c`, `lens_rx_frame()` ; § 7.6 pour le `0x06`).

Les sous-messages de la boucle de mise au point (`1C`, `1D`, `1F`, `22`, `2E`, `3C`, `2F`) sont des
messages ordinaires de ce pavage : l'objectif les aiguille par type comme n'importe quel autre
(analyse statique, non observé). weiziqian les appelle des « records » du `0x04`
(`docs/msg_0x04.md`) ; § 7.4.

### 4.1 Tailles boîtier → objectif

| Type | Taille | Envoyé par notre carte | Source de la taille |
|---|---|---|---|
| `0x01` | 33 | oui | traces (§ 7.1) ; `bench_core.c`, `listed_size()` |
| `0x03` | 21 | oui | traces ; `listed_size()` |
| `0x04` | 14 | oui | traces ; `listed_size()` |
| `0x07` | 2 | oui | traces ; `listed_size()` |
| `0x08` | 9 | oui | traces ; `listed_size()` |
| `0x09` | 5 | oui | traces ; `listed_size()` |
| `0x0A` | 17 | oui | traces ; `listed_size()` |
| `0x0B` | 3 | oui | traces ; `listed_size()` |
| `0x0C` | 2 | **jamais** | analyse statique, non observé ; weiziqian `docs/msg_0x0C.md` |
| `0x0D` | 2 | oui | traces ; `listed_size()` |
| `0x10` | 2 | oui | traces ; `listed_size()` |
| `0x14` | 16 | **jamais** | analyse statique, non observé |
| `0x15` | 1032 | **jamais** | analyse statique, non observé (il ne peut pas passer la limite Samyang de 255 octets, § 3.2) |
| `0x16` | 2 | **jamais** | `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 464 |
| `0x19` | 2 | non | analyse statique, non observé |
| `0x1B` | 6 | non | analyse statique, non observé |
| `0x1C` | 1 | oui | `listed_size()` ; weiziqian `docs/msg_0x04.md` |
| `0x1D` | 5 | oui | traces ; `listed_size()` ; weiziqian `docs/msg_0x04.md` |
| `0x1E` | 5 | non | analyse statique, non observé |
| `0x1F` | 14 | non | analyse statique, non observé ; weiziqian `docs/msg_0x04.md` |
| `0x22`, `0x2E` | 3 | non | analyse statique, non observé |
| `0x26`, `0x28`, `0x35` | 2 | non | analyse statique, non observé |
| `0x2F` | 3 | **jamais** | `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 92 ; weiziqian `docs/msg_0x04.md` |
| `0x34` | 24 | non | analyse statique, non observé |
| `0x3A` | 24 | non | analyse statique, non observé |
| `0x3B`, `0x3C` | 8 | non | analyse statique, non observé |
| `0x3D` | 24 | non | analyse statique, non observé |
| `0x3E` | 9 | non | analyse statique, non observé |
| `0x3F` | 2 | oui | traces ; `listed_size()` |
| `0x40` | 19 | Samyang seulement | `listed_size()` ; `samyang.md` |

Une table des tailles de messages pour les types jusqu'à `0x2C`, lue dans un firmware de bague
d'adaptation Sony, a été publiée par Leegong sur le forum Dyxum, « E-mount electronic protocol
reverse engineering » (sujet 119522), en mai 2017.

### 4.2 Tailles objectif → boîtier

| Type | Taille | Source |
|---|---|---|
| `0x01` | 33 | `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 9 ; `traces/sony.txt` ligne 11 |
| `0x02` | 8 | `traces/emount-bench-2026-09-28T17-45-01-034Z.txt` ligne 64 |
| `0x05` | 97 après un `0x0A` aux masques `FF 7F` (§ 7.10) ; 109 sur le Samyang AF 135 avant tout `0x0A` | 97 : `4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5, `traces/sony-2.txt`, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 30 ; 109 : analyse statique, non observé |
| `0x06` | 40 après un `0x0A` au masque `3F`, plus ce qui est accolé (§ 7.6) | `4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 11 ; `traces/195_sony.txt` ligne 37 (40 + 2) |
| `0x07` | 35 | `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 12 ; `traces/sony.txt` ligne 13 |
| `0x08` | 202 | `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 15 ; `traces/sony.txt` ligne 19 |
| `0x09` | 12 | `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 23 ; `traces/sony.txt` ligne 26 |
| `0x0A` | 17 | `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 39 ; `traces/sony.txt` ligne 32 |
| `0x0B`, `0x0D`, `0x10` | 3, 2, 2 | `4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 21, 25, 35 |
| `0x0C` | 2 | analyse statique, non observé ; weiziqian `docs/msg_0x0C.md` |
| `0x16` | 2 | `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 465 |
| `0x17` | 3 | analyse statique, non observé |
| `0x19` | 2 | analyse statique, non observé |
| `0x1B` | 11 | analyse statique, non observé ; weiziqian `docs/msg_0x1B.md` (10 octets de charge utile) |
| `1C`, `1D`, `1F` / `22`, `2E` / `3C` (accolés au `0x06`) | 2 / 3 / 4 | `1D 00` : `traces/195_sony.txt` ligne 37 ; `1C 00` : `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 116 ; les autres : analyse statique, non observé |
| `0x26`, `0x28`, `0x34`, `0x35` | 5, 36, 24, 40 | analyse statique, non observé |
| `0x3A`, `0x3B`, `0x3D`, `0x3E` | 24, 492, 64, 12 | analyse statique, non observé |
| `0x3F` | 66 | `traces/sony.txt` lignes 15-16 |

---

## 5. Vitesse du lien : `0x0C`

| | |
|---|---|
| Requête | `0C 02` (Google Doc : « appears to signal speed change » ; weiziqian `docs/msg_0x0C.md`, Sony A6000) |
| Réponse | `0C 01` des objectifs Sony et d'une bague Viltrox ; une TECHART LM-EA9 qui répond `0C 00` fait abandonner la poignée de main à un Sony a9 II (weiziqian `docs/msg_0x0C.md`) |
| Ensuite | les deux CS hauts environ 5 ms, puis 1,5 Mbaud (README de weiziqian) |

- **Bit 0 de la réponse = vitesse acceptée.** Le Tamron F051 ne le met que si le bit 1 de l'offset 1
  de sa propre réponse `0x07` est mis (`0x03` sur le F051, § 7.7), puis change de vitesse en plusieurs
  étapes internes ; le Samyang AF 135 répond `0C 01` aussitôt, suit une seconde poignée de main CS
  brève, et reste à 1,5 Mbaud jusqu'à ce qu'on lui retire l'alimentation, réveil de veille compris
  (analyse statique, non observé). Cette lecture explique l'abandon de l'a9 II sur `0C 00`.
  - *Désaccord.* weiziqian donne le sens de l'échange comme UNKNOWN ; le nôtre est seulement statique.
- **Notre carte n'envoie jamais `0x0C`** (`4_Firmware/include/bsk_bench_core.h` : refusé) et reste à
  750 000 bauds, que le Samyang AF 135 et le Sony FE 24-105 G acceptent pour toute la session (§ 6).
  Un objectif laissé à 1,5 Mbaud par un appareil photo est injoignable à 750 000 bauds jusqu'à ce
  qu'on coupe son alimentation (analyse statique, non observé, Samyang).

---

## 6. La session

### 6.1 Initialisation

**Ordre des requêtes.**

| Boîtier | Ordre | Source |
|---|---|---|
| NEX-7 | `01 07 0B 08 09 0D 10 0A` | `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` lignes 23, 31, 41, 51, 59, 67, 75, 83 |
| Sony A6000 | `01 07 0C 0B 08 09 0D 10 0A` | README de weiziqian § 3.1 |
| Sony a9 II | `01 07 0C 0B 3F 3D 08 09 0D 10 0A` | README de weiziqian § 3.1 |
| notre carte | `01 07 3F 08 0B 09 0D 10 0A` | `4_Firmware/components/session/init.c`, `init_reply()` |

**Requêtes.**

| Type | NEX-7 | Notre carte |
|---|---|---|
| `0x01` | `01 FF FF FF FF FF FF FF 01` + 24 × `00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 23) | la même (`init.c`, `INIT01`) |
| `0x07` | `07 00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 31) | `07 00` (`INIT07`) |
| `0x3F` | — | `3F 00` (`INIT3F`) |
| `0x08` | `08 C0 21 00 00 33 09 62 02` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 51) | `08 06 00 00 00 00 00 00 00` à un Samyang reconnu, `08` + 8 × `00` sinon (`body08_flags()`) |
| `0x0B` | `0B 60 00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 41) | `0B 60 00` (`INIT0B`) |
| `0x09` | `09 00 00 00 00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 59) | la même (`INIT09`) |
| `0x0D` | `0D 00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 67) | `0D 00` (`INIT0D`) |
| `0x10` | `10 1F` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 75) ; l'A6000 envoie `10 3F` à une bague Viltrox (weiziqian `docs/msg_0x10.md`) | `10 1F` (`INIT10`) |
| `0x0A` | `0A FF 7F 00 00 00 00 00 00 3F` + 7 × `00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 83) | la même (`INIT0A`) |

**Ce qu'exige l'objectif.** Ni le Samyang AF 135 ni le Tamron F051 ne vérifie qu'un message d'init
antérieur a été reçu avant de servir le suivant (analyse statique, non observé). Ils diffèrent sur
*le moment* où les messages d'init sont servis (analyse statique, non observé) :

- Samyang : tout type connu, à tout moment, avant ou après le `0x0A` ; une init servie alors que
  l'objectif émet déjà son flux est montrée par `4_Firmware/traces/sy135-2026-09-20-full.txt`
  lignes 8-41 (l'objectif était resté alimenté ; 29 `0x05` ont été reçus pendant l'init, ligne 41) ;
- Tamron : les messages d'init seulement avant le premier `0x0A` et tant qu'aucune réponse différée
  n'est en attente ; après, un `0x02` code 4 (détails dans `tamron.md`).

**Délais de réponse observés.** Samyang AF 135 : 5 à 9 ms pour les réponses d'init, 6 ms pour le
`0x0A`, 675 ms pour le `0x10` (`4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 8-39). Sony FE 24-105 G : 0 à 4 ms à son horloge, 22 ms pour le `0x0D`,
214 ms pour le `0x10` (`traces/sony.txt` lignes 10-32). Sony 28-70 avec un NEX-7 : 583 ms pour le
`0x10` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 21-22). Sony SELP1650 : environ 1,3 s pour le `0x10` (weiziqian `docs/msg_0x10.md`).

**La politique de notre carte** (`init.c` ; délais dans `session.c`, `bsk_session_params_default()`) :

| Requête | Délai | Sans réponse |
|---|---|---|
| `0x01` | 300 ms | trois essais ; puis, une fois par session, une « réinitialisation douce », le `0x0A` seul (400 ms), et toute l'init à nouveau ; muet après cela : un échec compté |
| `0x07`, `0x3F`, `0x08` | 300, 300, 400 ms | toléré : pas d'identité, pas de nom, pas de plage d'ouverture |
| `0x0B`, `0x09`, `0x0D` | 300 ms chacun | requis : l'init s'arrête au premier manquant, la boucle est démarrée quand même |
| `0x10` | 8 s | la boucle est démarrée quand même |
| `0x0A` | 400 ms | la boucle est démarrée quand même |

- `0x07`, `0x3F`, `0x08`, `0x0B`, `0x09`, `0x0D` sont renvoyés à l'identique, trois envois au plus en
  tout, parce que les recevoir deux fois ne change rien dans l'objectif d'aucun des deux fabricants
  (analyse statique, non observé). **`0x0A` et `0x10` ne sont jamais renvoyés** : un second `0x0A`
  ramène un Tamron à sa phase d'init et arrête les moteurs d'un Samyang ; un second `0x10` relance une
  prise de références (`init.c`, `idempotent()`).
- Une réponse plus courte que ce qu'on y lit compte comme une absence de réponse : `0x07` sous
  4 octets, `0x08` sous 6, `0x10` sous 2 (`lens_rx.c`, `lens_rx_full()`).
- La boucle (§ 6.2) démarre après la réponse au `0x0A`, ou, pour un Samyang reconnu, avec le `0x10`
  (`init.c`, `loop_start()`) ; le pourquoi est dans `samyang.md`.
- Après l'init, la carte attend un premier `0x05` : 500 ms, puis 300 ms de plus avant de compter un
  échec (`session.c`, `first05_ms`, `probe05_ms`).

### 6.2 La boucle, une trame par VD

**Côté boîtier.**

- Une paire par VD : une trame `0x03`, puis une trame `0x04`, classe 1, même numéro de séquence.
- Un vrai NEX-7 commence le `0x03` 8,59 ms et le `0x04` 10,12 ms après le front descendant de VD
  (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt`
  lignes 85, 87 et 93 : VD à 7258313 µs, BODY_CS à 7266899 et 7268434 µs). Notre carte utilise la
  même phase : `0x03` à VD + 8,6 ms, `0x04` à VD + 10,1 ms (`4_Firmware/components/txn/txn.c`,
  `PAIR03_US`, `PAIR04_US`).
- Les messages de mise au point voyagent **après le `0x04`, dans la même trame** : NEX-7
  `04 … 1D FF FF 10 2C` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 365) ; notre carte, `traces/195_sony.txt` ligne 36
  (`txn.c`, `bsk_txn_attach()`).
- Notre carte n'envoie rien entre son `0x03` et son `0x04` : une trame demandée dans cet intervalle
  part juste après le `0x04` (`txn.c`, `hold()`, `release()`).

**Côté objectif.**

- Une trame `0x05` puis une trame `0x06` par VD, classe 1. Avec un NEX-7, le Sony 28-70 envoie son
  `0x05` 9,8 ms après le `0x04` du boîtier et son `0x06` 0,74 ms plus tard (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 29-31).
- **Quand un objectif émet son flux** (quand il envoie `0x05`/`0x06` sans qu'on le lui demande) :
  - Sony 28-70 : dès la réponse au `0x0A`, avant le premier `0x03` du boîtier (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 24-28) ;
  - Samyang AF 135 : seulement après un `0x0A` dont les masques ne sont pas tous nuls, et alors un
    `0x05` par `0x03` reçu et un `0x06` par `0x04` reçu, dans la période de VD suivante ; un boîtier
    qui cesse d'envoyer la paire ne reçoit plus d'état, et le traitement propre de l'objectif
    s'arrête avec elle (analyse statique, non observé ; `samyang.md`) ;
  - Tamron F051 : après le premier `0x0A`, sur sa propre minuterie de trame, que des `0x03`/`0x04`
    arrivent ou non (analyse statique, non observé).
- **Arrêter le flux** : un `0x0A` dont tous les masques sont à zéro. Après le `0A 00 … 00` du NEX-7 et
  son écho, le Sony 28-70 n'envoie aucun `0x05`/`0x06` pendant les 549 ms qui précèdent sa réponse au
  `0x16` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt`
  lignes 462-465), alors que ce même objectif émettait son flux sans aucun `0x03` au démarrage
  (lignes 24-28).
- **Perte** : notre carte déclare le lien perdu après 2 s sans `0x05` ni `0x06`, et oublie les données
  d'un flux muet depuis 2 s (`session.c`, `lost_ms`, `watch_due()`). Ni Samyang ni Tamron n'a de délai
  d'expiration de session : un objectif dont le boîtier se tait garde son état (analyse statique, non
  observé).

### 6.3 Extinction

Ce que fait un NEX-7 à la mise hors tension, avec un Sony 28-70
(`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt`) :

| Ligne | Boîtier | Objectif |
|---|---|---|
| 360-361 | `0x03` offsets 0-1 `C2 2E` → `EC 00`, offset 10 `06` → `02` ; `0x04` offset 10 `01` → `09` | |
| 365, 445, 453, 461 | `1D FF FF 10 2C`, puis trois `1D 00 00 00 2C` (§ 7.4.2) | `1D 00` deux trames plus tard (371, 451, 459) |
| 373 | `0x04` offset 6 `3D` → `00` | |
| 462-463 | `0A` + 16 × `00` | l'écho |
| 464-465 | `16 01` | `16 00`, 549 ms plus tard |

Notre carte n'envoie jamais `0x16` (`bsk_bench_core.h` : refusé). Elle termine une session en
arrêtant la boucle, en mettant TXD, BODY_CS et VD au repos, et en coupant les rails (`session.c`,
`to_off()`, `lines_rest()`).

---

## 7. Les messages

### 7.1 `0x01` — capacités (B→L et L→B, classe 2, 33 et 33)

- **Requête** : `01 FF FF FF FF FF FF FF 01` + 24 × `00`, du NEX-7 et de notre carte (§ 6.1).
- **Réponse** : offsets 0-31.
- **Règle du bitmap** : bit *n* du bitmap petit-boutiste qui commence à l'offset 0 mis ⇒ type de
  message *n* + 1 pris en charge (weiziqian, `https://github.com/weiziqian/E-mount-protocol-RE/blob/main/docs/msg_0x01.md`,
  « u64 LE bitmap », offsets 0-7). Appliquée :

| Qui | Offsets 0-11 | Types listés |
|---|---|---|
| boîtier, NEX-7 et le nôtre | `FF FF FF FF FF FF FF 01 00 00 00 00` | `0x01` à `0x39` |
| Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 9) | `FF 9F 38 5D A2 60 18 5E 00 00 00 00` | 01-0D, 10, 14, 15, 16, 19, 1B, 1C, 1D, 1F, 22, 26, 28, 2E, 2F, 34, 35, 3A, 3B, 3C, 3D, 3F |
| Sony FE 24-105 G (`traces/sony.txt` ligne 11) | `FF 9F FF 5D EE 60 18 DE FF 0F F8 01` | 01-0D, 10-19, 1B, 1C, 1D, 1F, 22, 23, 24, 26, 27, 28, 2E, 2F, 34, 35, 3A, 3B, 3C, 3D, 3F, 40-4C, 54-59 |

- Le Sony 24-105 met des bits au-delà de l'offset 7 : lus selon la même règle, ils nomment les types
  `0x41` à `0x59` ; on ne sait pas si la règle s'étend jusque-là.
- Les deux bitmaps d'objectif listent `0x02`, `0x05` et `0x06`, des types que ces objectifs
  envoient ; le Samyang AF 135 se bloque s'il les reçoit (§ 4), si bien qu'un bit mis ne veut pas
  dire « envoie-le-moi ».
- **Notre carte ne lit que la présence de la réponse** (`init.c`, étape `S_Q01`). Le Samyang AF 135
  lit trois octets de la requête pour régler des modes internes (analyse statique, non observé ;
  `samyang.md`).

### 7.2 `0x02` — refus (L→B, 8 octets)

`02 <class> <type> <code> 00 00 00 00` (Tamron F051 ; analyse statique, non observé) :

| Code | Cause | Champs classe et type |
|---|---|---|
| 1 | dernier octet différent de `55` | `FF FF` |
| 2 | premier octet différent de `F0` | `FF FF` |
| 3 | somme de contrôle fausse | `FF FF` |
| 4 | un message de type 0 ou ≥ `0x40`, ou un type refusé dans l'état courant | classe reçue ; type = le **premier** message de la trame, `FF` si le refusé était le premier |

- Un `0x02` par trame au plus ; les messages qui précèdent le refusé ont été exécutés (analyse
  statique, non observé).
- Le Sony FE 24-105 G envoie ce format, en classe 2 : `02 FF FF 01 00 00 00 00` et
  `02 FF FF 02 00 00 00 00` (`traces/emount-bench-2026-09-28T17-45-01-034Z.txt` lignes 64 et 67).
- Le Samyang AF 135 a un `0x02` dans sa table d'émission et ne l'envoie jamais (analyse statique, non
  observé).
- Notre carte ne le décode pas : un `0x02` n'est pas la réponse d'une requête, qui court alors
  jusqu'à son délai (`txn.c`, `bsk_txn_on_event()`, cas `BSK_PHY_FRAME`).

### 7.3 `0x03` — état du boîtier, par trame (B→L, classe 1, 21 octets)

| Offset | NEX-7 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 92-108) | Notre carte (`txn.c`, `m03` initial) | Ce que les objectifs en font |
|---|---|---|---|
| 0-1 | `C2 2E` dans la boucle ; `12 41` dans la première trame (ligne 28) ; `EC 00` à l'extinction (ligne 360) | `C2 2E` | inconnu ; weiziqian (`docs/msg_0x03.md`) : état du boîtier, varie à chaque trame |
| 2 | `00` | `00` | — |
| 3-4 | code d'ouverture (§ 8.1), ici `0x1459` | code d'ouverture | Samyang AF 135 : la cible du diaphragme ; Tamron F051 : la cible du diaphragme si le bit 7 de l'offset 7 vaut 0 (analyse statique, non observé) |
| 5-6 | le même code | le même code (`session.c`, `session_aperture_hold()`) | Tamron F051 : la cible du diaphragme si le bit 7 de l'offset 7 vaut 1 (analyse statique, non observé) |
| 7 | `1C` ; `94` dans la première trame (ligne 28) | `1C` | Tamron F051 : le bit 7 choisit 3-4 ou 5-6 (analyse statique, non observé) |
| 8-9 | `00 00` | `00 00` | — |
| 10 | longueur du « cycle » : `06` dans la boucle, `01` à la première trame, `02` à l'extinction | `06` | le cycle du bit d'attente du `0x1D` (§ 7.4.2) |
| 11 | compteur `00` … `05`, un pas par trame (lignes 92, 96, 100, 104, 108) | `00`, constant | le bit d'attente du `0x1D` seulement (§ 7.4.2) |
| 12 | `00`/`01`, en alternance à chaque trame | bit 4 mis pendant 30 paires après chaque `0x1D`, `00` sinon (`4_Firmware/components/session/drive.c`, `AF_OFF`, `AF_BIT`, `AF_FRAMES`) | Samyang AF 135 : les bits 3-4 choisissent le profil de vitesse de la mise au point, le bit 3 aussi le profil du diaphragme ; Tamron F051 : les bits 3-4 choisissent le mode du diaphragme ; aucun fabricant ne conditionne le départ d'un `0x1D` au bit 4 (analyse statique, non observé) |
| 13-14 | `02 00` | `02 00` | Tamron F051 : certaines valeurs choisissent le mode du diaphragme (analyse statique, non observé) |
| 15 | `02` ou `03` | `02` | inconnu |
| 16 | `01` | `01` | inconnu |
| 17-19 | `00 00 00` | `00 00 00` | — |

- **Ouverture.** Notre carte écrit le même code en 3-4 et en 5-6 ; f/1.8 (`0x11B2`) au début de
  chaque session, borné à la plage de la réponse `0x08` (`session.c`, `AP_F18` ; `cmd.c`,
  `session_aperture()`). weiziqian (`docs/msg_0x03.md`) lit 5-6 comme l'ouverture que demande le
  boîtier et 3-4 comme `0x1000` dans la première trame, égal à 5-6 ensuite.
- **Longueur.** Les boîtiers Sony accolent un `2F xx xx` (§ 7.4.6) au `0x03` des objectifs natifs :
  24 octets de messages par trame (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 92 ; weiziqian : 23 octets de charge utile aux natifs, 20 aux bagues).
  Notre carte ne l'accole jamais.

### 7.4 `0x04` — état du boîtier et ordres de mise au point (B→L, classe 1, 14 octets + messages accolés)

**En-tête**, offsets 0-12 :

| Offset | NEX-7 | Notre carte (`txn.c`, `m04` initial) | Notes |
|---|---|---|---|
| 0-1 | `00 00` | `00 00` | constant sur tous les boîtiers (weiziqian `docs/msg_0x04.md`) |
| 2 | `19` | `19` | constant |
| 3 | `83` avec les objectifs AF Sony (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 29 ; `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-55mm-init.txt` ligne 109), `81` avec les objectifs manuels et pendant les premières trames du 55 mm (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-voigtlander-15mm-f4.5-inf.txt` ligne 14, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-zeiss-28mm-at-2.8-init.txt` ligne 27, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-55mm-init.txt` ligne 29) | `81` ; bit 1 mis (`83`) pendant que la bague de l'objectif pilote l'ouverture (`4_Firmware/components/session/ring.c`, `role()`, `BODY_AF_OFF`, `BODY_AF_BIT`) | bit 1 ci-dessous |
| 4-5 | `00 00` | `00 00` | constant |
| 6 | `3D` avec les objectifs Sony ; `55` avec les objectifs manuels (mêmes lignes) ; `00` dès le début de l'extinction (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 373) | `3D` | weiziqian : `3B`, `28`, `21`, `18` sur d'autres boîtiers ; sens inconnu |
| 7 | `00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 29) | `00` | contesté, § 11 ; weiziqian : `1F` d'un A6000 vers un objectif à ID E-mount, `00` vers un ID ancien |
| 8-9 | `00 00` | `00 00` | — |
| 10 | `01` dans la boucle, `09` à l'extinction (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 361) | `01` | weiziqian : un code d'état ; Sony a9 II `09` au repos, `40`/`41` avec des ordres de mise au point |
| 11-12 | `00 00` | `00 00` | — |

**Bit 1 de l'offset 3.**

- Tamron F051 : mis, la bague de mise au point manuelle de l'objectif est découplée (analyse
  statique, non observé).
- Samyang AF 135 : une des conditions pour resserrer ses limites logicielles de mise au point, et lu
  à l'arrêt d'un mouvement (analyse statique, non observé ; `samyang.md`).
- weiziqian (`docs/autofocus.md`) : `83` = le boîtier pilote la mise au point, `81` = la bague de
  l'objectif pilote la mise au point, POSSIBLE.
- Notre carte : mis quand on confie l'ouverture à la bague, « l'objectif lâche la mise au point »
  (`ring.c`).
- Aucun des deux fabricants ne le teste sur le chemin d'un `0x1D` (analyse statique, non observé).

**Messages accolés.** Ils suivent le `0x04` dans sa trame ; weiziqian en a vu deux dans une même
trame (`2F` + `1C`, `2F` + `1F` ; `docs/msg_0x04.md`). Notre carte en accole un au plus (`txn.c`,
`bsk_txn_attach()`).

#### 7.4.1 `0x1C` — arrêt (1 octet)

- Arrête l'ordre de mise au point en cours ; remplace tout ordre en cours (analyse statique, non
  observé).
- **Acquittement**, accolé à un `0x06` ultérieur : `1C 00` sur le Sony FE 24-105 G
  (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` lignes 114-116) ; `1C 00` sur le Samyang AF 135,
  après l'arrêt du moteur, ou après un arrêt forcé à 1,2 s ; `1C 01` sur le Tamron F051 (analyse
  statique, non observé).
- Notre carte l'envoie seul dans une trame de classe 1, et le renvoie toutes les 1,5 s, trois envois
  au plus, jusqu'à un acquittement `1C` de valeur quelconque ou un objectif immobile
  (`4_Firmware/components/session/motion.c`, `STOP_MS`, `SENDS`, `stopped()` ; `drive.c`,
  `drive_stop()`).
- Aucun `0x1C` n'est nécessaire entre deux `0x1D` dans l'objectif d'aucun des deux fabricants
  (analyse statique, non observé).

#### 7.4.2 `0x1D` — déplacer la mise au point (5 octets)

| Offset | Champ |
|---|---|
| 0-1 | valeur, u16 (signée en mode relatif) |
| 2 | amplitude d'oscillation |
| 3 | drapeaux |

**Drapeaux**, disposition identique dans le Tamron F051 et dans douze firmwares Samyang (analyse
statique, non observé) :

| Bits | Sens |
|---|---|
| 0-1 | **unité** de la valeur : 0 = pas moteur ; 2 = multiples d'une unité que l'objectif définit ; 3 = unité de distance Sony (§ 8.3) ; 1 = refusée par les deux fabricants |
| 2 | 0 = cible absolue, 1 = déplacement relatif signé |
| 3 | attendre le cycle : l'ordre ne part qu'à un point donné du cycle compté par les offsets 10-11 du `0x03` (Samyang : tant que l'offset 11 ≠ 0, il attend ; Tamron : il part au tick qui suit offset 11 = offset 10 − 1) |
| 4-5 | échelle d'une oscillation dont l'amplitude est l'offset 2 |
| 6-7 | côté d'arrivée pour une cible absolue (dépasser, puis revenir) |

- Les fabricants diffèrent sur les unités qu'ils refusent et sur les constantes des bits 6-7
  (`samyang.md`, `tamron.md`).
- **Le NEX-7** envoie `1D FF FF 10 2C` et `1D 00 00 00 2C` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 365, 445, 453, 461).
  Selon la disposition ci-dessus : relatif, attente du cycle, échelle d'oscillation 2, pas moteur,
  valeur −1 avec une amplitude `0x10`, puis 0. La position du `0x06` du Sony 28-70 passe de 16382 à
  16381 (lignes 363 et 367).
- **Notre carte** envoie `1D lo hi 00 00` : une cible absolue en pas moteur, sans attente, sans
  oscillation, sans côté d'arrivée (`drive.c`, `drive_goto()`). Ses cibles restent dans les limites du
  `0x06`, resserrées de 5 pas (§ 7.6). Elle renvoie le même `0x1D` après 1 s sans mouvement ni
  acquittement, trois envois au plus (`motion.c`, `START_MS`, `SENDS`, `motion_expire()`). Le Sony
  FE 24-105 G bouge sur cet ordre (`traces/195_sony.txt` lignes 36-37 et 49-51).
- **Cible au-delà d'une limite** : ramenée à la limite, sans erreur. Sony FE 24-105 G :
  `1D 00 00 00 00` finit à sa limite basse, 15331 (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt`
  lignes 408 et 416-430). Samyang et Tamron : même écrêtage ; déjà à la limite, pas de mouvement et
  tout de même un acquittement (analyse statique, non observé).
- **Acquittement** `1D xx`, accolé à un `0x06` ultérieur :
  - Sony FE 24-105 G : `1D 00` dans le **premier** `0x06` après l'ordre, 20 ms plus tard, alors que
    les offsets 20-21 sont encore à 223 pas de la cible (`traces/195_sony.txt` ligne 37) : sur cet
    objectif, l'acquittement ne veut pas dire « arrivé » ;
  - Sony 28-70 avec un NEX-7 : `1D 00` deux trames après l'ordre, placé **avant** le `0x06` dans sa
    trame (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 371) ;
  - Samyang AF 135 : toujours `1D 00`, à l'arrêt du moteur ; un ordre remplacé par un `1D`, `1F`,
    `3C` ou `1C` est acquitté `1D 00` lui aussi ; un `0x0A` l'annule sans acquittement (analyse
    statique, non observé) ;
  - Tamron F051 : `1D 00` fait, `1D 01` unité refusée ou ordre interrompu par un `3C` ; un ordre
    remplacé par un autre `0x1D` reçoit un seul acquittement, le dernier ; remplacé par `1C`, `1F` ou
    `34`, aucun (analyse statique, non observé).
- *Désaccords* avec weiziqian :
  - drapeaux : « bits 0-2 = mode (0, 3, 4, 6), bit 3 ignored, bits 4-7 unknown » (`docs/autofocus.md`).
    Ses modes 0, 3, 4, 6 sont exactement notre unité 0 ou 3 avec ou sans le bit 2 ; nous divergeons
    sur le bit 3 et sur les bits 4-7, sur des bases statiques seulement ;
  - « `0x1D` is probably a frame length, not a message ID; no manufacturer is known to implement
    one » (`docs/msg_0x1D.md`), alors que son `docs/autofocus.md` le décrit comme un record du
    `0x04`. Le nôtre : les deux fabricants aiguillent le type `0x1D` comme n'importe quel autre type
    (analyse statique, non observé), et il est sur le fil comme un message après le `0x04` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 365 ; `traces/195_sony.txt`
    ligne 36) ;
  - un `0x1D` remplacé par un nouveau « has no completion event » (`docs/autofocus.md`). Le Samyang
    AF 135 acquitte le remplacé `1D 00` (analyse statique, non observé) ; notre code l'attend
    (`motion.c`, commentaire de `mv_frame()`).

#### 7.4.3 `0x1F` — balayage (14 octets)

Un balayage de la mise au point à travers une fenêtre à vitesse constante, pour que le boîtier
puisse échantillonner l'image pendant que la mise au point bouge (weiziqian `docs/autofocus.md`
§ 3.3, « Scan »). Le Samyang AF 135 et le Tamron F051 découpent les 13 octets qui suivent le type en
les mêmes champs (analyse statique, non observé). Les sens ci-dessous sont ceux du Samyang AF 135
(analyse statique, non observé) ; ce que le Tamron F051 fait de chaque champ n'est pas établi.

| Offset | Bits | Champ |
|---|---|---|
| 0 | 0-1 | fenêtre : 0 = les limites logicielles de mise au point de l'objectif ; 1 = deux autres seuils de l'objectif, ceux des bits 3-4 de l'offset 0 du `0x06` (§ 7.6) ; 2 = de B à A (offsets 4-7) ; 3 = autour du centre C (offsets 11-12), de C − B à C + A, maintenue dans les limites logicielles |
| 0 | 2-3 | où commence le balayage : 0 = au-delà de A, en descendant ; 1 = au-delà de B, en montant ; 2 ou 3 = au-delà de l'extrémité la plus proche de la position courante |
| 0 | 4-5 | fenêtre 3 seulement : 0 = A et B sont mesurés depuis C ; sinon C n'est pas utilisé (en pas, la fenêtre devient les limites logicielles ; dans l'unité de l'objectif, A et B sont des positions) |
| 0 | 6-7 | non nul : l'élan de la première course est doublé |
| 1 | — | diviseur des calculs d'élan et de vitesse ; ne doit pas valoir 0 |
| 2 | 0 | non lu par le Samyang AF 135 |
| 2 | 1 | 1 = après le balayage, un troisième mouvement de retour à C |
| 2 | 2-5 | unité de A et B, fenêtres 2 et 3 : 0 = pas moteur. Fenêtre 2 : les quatre bits mis = unité de distance Sony (§ 8.3) ; toute autre valeur = les limites logicielles remplacent A et B. Fenêtre 3 : bits 2-3 = 2 et bits 4-5 = 2 = multiples d'une unité que l'objectif définit ; toute autre valeur termine le balayage aussitôt |
| 2 | 6-7 | avec l'offset 8, le dépassement de la seconde course |
| 3 | 0-5 | vitesse de balayage, grandeur |
| 3 | 6-7 | unité de la vitesse de balayage : 2 est la seule valeur acceptée ; toute autre termine le balayage aussitôt |
| 4-5 | — | A, u16 |
| 6-7 | — | B, u16 |
| 8 | — | dépassement de la seconde course (avec les bits 6-7 de l'offset 2) |
| 9 | — | élan de la première course |
| 10 | — | non lu par le Samyang AF 135 |
| 11-12 | — | C, u16 ; 0 = la position courante |

**Ce que fait le Samyang AF 135** (analyse statique, non observé) : première course, à vitesse fixe,
jusqu'à l'extrémité de départ plus l'élan ; une fois le moteur immobile, seconde course, à la vitesse
de balayage, à travers la fenêtre jusqu'à l'extrémité opposée plus le dépassement ; puis, si le bit 1
de l'offset 2 est mis, retour à C. Il acquitte alors `1F 00`. Une première course non achevée en
1,2 s, ou une valeur de champ qu'il refuse, finit aussi par `1F 00`. Le Tamron F051 acquitte `1F 00`
ou `1F 01` (analyse statique, non observé).

**Ce qu'envoie un boîtier.** weiziqian a vu un a9 II envoyer `1F 02 02 83 88 3D 49 ED 47 3F 46 03 00 00`
et `1F 06 02 83 98 7D 45 F5 43 10 52 03 00 00` à un objectif Yongnuo, après un `2F`
(`docs/autofocus.md` § 3.3 ; `docs/msg_0x04.md`). Lu avec la table ci-dessus : fenêtre 2, départ
au-delà de A (`02`) ou au-delà de B (`06`), pas, retour à C, vitesse 8 ou 24 avec l'unité 2,
A = 18749 ou 17789, B = 18413 ou 17397.

- *Désaccord.* weiziqian lit le bit 0 de l'offset 0 comme « centred form » et les offsets 1-2 et 8-10
  comme inconnus. Avec les valeurs observées, sa « centred form » est notre fenêtre 3 face à la
  fenêtre 2 ; nous lisons les bits 0-1 de l'offset 0 comme un seul champ, et donnons un rôle aux
  offsets 1, 2, 8 et 9, sur des bases statiques seulement.
- Notre carte ne l'envoie jamais.

#### 7.4.4 `0x22` et `0x2E` — conversions (3 octets)

`22 vL vH` convertit une position en pas moteur vers l'unité de distance Sony (§ 8.3) ; `2E vL vH`
fait la conversion inverse. Rien ne bouge, et l'ordre de mise au point en cours n'est pas remplacé ;
la réponse arrive sous la forme `22 vL vH` ou `2E vL vH` accolée à un `0x06` ultérieur (analyse
statique, non observé, les deux fabricants). Notre carte ne les envoie jamais.

- *Désaccord.* Le Google Doc liste `0x22` comme « absolute motor movement ». Le nôtre est seulement
  statique.

#### 7.4.5 `0x3C` — aller à une limite (8 octets)

Une valeur signée aux offsets 1-2 : son signe donne le sens, et sur le Tamron F051 sa grandeur donne
la vitesse ; l'objectif va jusqu'à sa limite logicielle de ce côté et acquitte `3C xx 00 00`
(4 octets) une fois arrivé, `xx` bits 0-1 = le sens reçu (analyse statique, non observé).
weiziqian : « Drive », événement `3C p 00 00` (`docs/autofocus.md`). Notre carte ne l'envoie jamais.

#### 7.4.6 `0x2F` — écho d'indice de ligne (3 octets)

- Le NEX-7 accole `2F xx xx` à chaque `0x03` d'un objectif natif, deux octets égaux, `15`, `16` ou
  `17` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 92 et 104). Les mêmes valeurs défilent dans les offsets 77-78 du `0x05` de
  l'objectif (§ 7.5).
- weiziqian (`docs/msg_0x03.md`, `docs/msg_0x05.md`) : un indice de ligne de la table optique que
  l'objectif émet dans son flux, PROBABLE ; un objectif Yongnuo y réagit.
- Le Samyang AF 135 et le Tamron F051 n'en font rien (analyse statique, non observé).
- Notre carte ne l'envoie jamais (`bench_core.c` : absent de la liste blanche ; `txn.c`, commentaire
  au-dessus du `m03` initial).

### 7.5 `0x05` — état de l'objectif (L→B, classe 1)

**Disposition.** Le `0x05` est fait de blocs, choisis par les masques du `0x0A` (§ 7.10). Les tailles
des blocs, lues dans le Tamron F051 (analyse statique, non observé), avec les offsets qu'ils
couvrent :

| Bloc | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 | 17 | 18 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Octets | 8 | 1 | 8 | 3 | 10 | 28 | 2 | 6 | 1 | 2 | 8 | 6 | 6 | 6 | 1 | 6 | 3 | 3 |
| Offsets | 0-7 | 8 | 9-16 | 17-19 | 20-29 | 30-57 | 58-59 | 60-65 | 66 | 67-68 | 69-76 | 77-82 | 83-88 | 89-94 | 95 | 96-101 | 102-104 | 105-107 |

Les blocs 1 à 15 font 97 octets avec le type : la longueur de tout `0x05` observé après un
`0x0A FF 7F …`, sur le Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5), le
Sony FE 24-105 G (`traces/sony-2.txt`, tous les `0x05`) et le Sony 28-70 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 30). Les
18 font 109, le Samyang AF 135 avant tout `0x0A` (analyse statique, non observé) et la variante de
trame de 117 octets de weiziqian (`docs/msg_0x05.md`).

**Champs.**

| Offset | Champ | Preuve |
|---|---|---|
| 0-1 | ouverture courante, code § 8.1 | `0x11B2` = f/1.8 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5) ; `0x1405` = f/4 sur le Sony FE 24-105 G (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 125) ; lu par notre carte (`lens_rx.c`, `ap`) |
| 2-3 | la même valeur | mêmes lignes ; weiziqian |
| 4 | trames restantes avant que l'ouverture n'atteigne sa cible | weiziqian `docs/msg_0x05.md`, CERTAIN |
| 8 | bit 0 = ouverture au repos | weiziqian, PROBABLE |
| 9-12, 13-16 | deux paires dupliquées, 42/42 et 340/340 sur les objectifs AF, 0 sur les manuels | Samyang AF 135 : 42 et 340 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5) ; weiziqian |
| 17-18, 19 | un code d'ouverture publié par l'objectif quand le bit 0 de l'offset 19 est mis | notre carte le prend pour l'ouverture réglée par la bague de l'objectif (`lens_rx.c`, `ap_ring` ; `ring.c`, `aperture()`) ; Samyang AF 135 : mis seulement quand sa bague pilote l'ouverture (analyse statique, non observé) ; weiziqian : 17-18 sur la grille des ouvertures, 19 un booléen, tous deux nuls sur chaque objectif Sony qu'il a mesuré |
| 20-21 | distance de mise au point, unité de distance Sony (§ 8.3) ; `0x0700` = infini | Sony FE 24-105 G : 1792 à l'infini, 295 à la distance minimale (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` lignes 125 et 583 ; `traces/sony_boutons.txt` ligne 53) ; Samyang AF 135 à l'infini : `0x0700` (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5) ; non lu par notre carte |
| 22 | drapeaux : bit 7 = moteur de mise au point en service, bit 6 = objectif en mouvement | Sony FE 24-105 G : `80` au repos, `C0` dans la trame qui suit un `0x1D` (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` lignes 409 et 414) ; Tamron F051 (analyse statique, non observé) ; weiziqian : bit 6 CERTAIN ; non lu par notre carte (§ 11) |
| 23 | distance de mise au point grossière, 255 à l'infini | Sony FE 24-105 G : 255 à l'infini, 108 à la distance minimale (mêmes lignes 125 et 583) ; Samyang AF 135 : `FF` (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5) ; weiziqian : environ −32 × dioptries |
| 24-25 | focale, 0,1 mm, première valeur | Sony FE 24-105 G : 243 à 24 mm, 1006 à 105 mm (`traces/195_sony_boutons.txt` ligne 38 ; `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 125) ; Samyang AF 135 : 1350 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5) |
| 26-27 | focale, 0,1 mm, seconde valeur | Sony FE 24-105 G : 240 et 1050 (mêmes lignes), des valeurs rondes aux deux bouts de son zoom ; Samyang AF 135 : 1350 ; lu par notre carte comme la focale nominale (`lens_rx.c`, `focal_nominal`) |
| 30-31 | une fonction des offsets 0-1 | weiziqian : `pl[0..1] − pl[30..31]` constant sur un Voigtländer ; désaccord ci-dessous |
| 32-59 | lignes de correction optique et un second codage de l'ouverture | weiziqian `docs/msg_0x05.md`, `docs/optical_data.md` ; non lu par notre carte |
| 60 | octet signé bague / mouvement | **contesté**, ci-dessous et § 11 ; lu par notre carte (`lens_rx.c`, `move`) |
| 62 | commutateur sur le fût : bits 0-1 `01` ou `03` | Samyang AF 135 : `03` dans sa configuration M2 forcée en mise au point manuelle, `01` en M1 forcée en autofocus (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` lignes 5 et 7, sous les commentaires des lignes 4 et 6) ; Sony FE 24-105 G : `01` puis `03` (`traces/sony_boutons.txt` lignes 53 et 113) ; notre carte lit le bit 1 comme « mise au point manuelle » (`ring.c`, `SW_MF`) |
| 64 | commandes du fût : bit 3 le bouton de mise au point, bit 4 la stabilisation | notre carte : le bit 3 est le bouton du fût du Samyang AF 135 (`4_Firmware/components/session/mark.c`, `BTN_BIT`), le bit 4 le stabilisateur (`session.c`, `bsk_session_status()`, champ `oss`) ; Sony FE 24-105 G : `10`, `00`, `18` (`traces/sony_boutons.txt` lignes 53, 293, 652) |
| 66 | autres commandes du fût | lu brut et seulement journalisé par notre carte (`lens_rx.c`, `o66`) ; Sony FE 24-105 G : `00`, `30` (`traces/sony_boutons.txt` lignes 53, 772) |
| 77-78 | indice de ligne de la table optique | weiziqian, CERTAIN ; paire égale `15 15`, `16 16`, `17 17` sur le Sony 28-70 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 90-110) ; `00 AE`, `00 6D`, `00 42` sur le Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` lignes 5, 7, 9) |
| 81-82 | focale effective, 0,1 mm, corrigée du pompage de mise au point | Sony FE 24-105 G : 245 à l'infini et 326 à la distance minimale à 24 mm, 1008 et 1142 à 105 mm (`traces/195_sony_boutons.txt` ligne 38, `traces/sony_boutons.txt` ligne 53, `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` lignes 125 et 583) ; Samyang AF 135 : 1350 à l'infini (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 5) |

Là où les lignes `0x05` d'une capture de banc sont coupées en deux (`+0/105`, `+64/105`), la ligne
citée est la première.

**Offset 60.** Trois lectures :

- Samyang AF 135 : `+1` ou `−1` quand la bague de mise au point bouge, remis à zéro à chaque `0x04`
  reçu (analyse statique, non observé) ;
- Tamron F051 : un compte signé de fronts de la bague, le sens du mouvement (analyse statique, non
  observé) ;
- weiziqian (`docs/msg_0x05.md`) : le sens de la bague de mise au point, `01`/`FF`, tenu une dizaine
  de trames, « moves the body commands do not set it » ; le Google Doc : « focus moving flag », `00`
  immobile, `FF` plus loin, `01` plus près.
- Le Sony FE 24-105 G le laisse à `00` pendant qu'un `0x1D` le déplace et que le bit 6 de l'offset 22
  est mis (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 414).
- Notre carte s'en sert deux fois : comme « l'objectif bouge » quand elle suit un mouvement
  (`motion.c`, `mv_frame()` ; `4_Firmware/components/session/still.c`, `still()`), et en somme
  d'impulsions de bague quand la bague pilote l'ouverture (`ring.c`, `aperture()`). Contesté, § 11.

*Désaccords.* weiziqian dit que chaque objectif Sony qu'il a mesuré envoie les offsets 20-21
constants à `0x0700` et les offsets 81-82 à zéro ; le Sony FE 24-105 G envoie les deux variant avec
la mise au point (lignes ci-dessus). Il lit les offsets 24-27 comme les focales grand-angle et télé
d'un zoom ; sur le Sony FE 24-105 G, les deux valeurs suivent le zoom, 243 et 240 à 24 mm, 1006 et
1050 à 105 mm (lignes ci-dessus). Le Google Doc donne les offsets 30-31 comme l'ouverture (`0x00` la
plus lumineuse à `0x4AB` la plus sombre) ; weiziqian montre qu'ils suivent les offsets 0-1, et notre
carte lit l'ouverture en 0-1, ce qui concorde avec la plage du `0x08` sur les deux objectifs
(§ 7.8).

Notre carte ne lit un `0x05` que s'il a au moins 29 octets (offsets 0-27), et seulement après le
démarrage de la boucle (`lens_rx.c`, `MIN05`, `lens_rx_loop()`).

### 7.6 `0x06` — état de la mise au point (L→B, classe 1)

**Disposition.** Des blocs choisis par le `0x0A` (§ 7.10) ; tailles lues dans le Tamron F051 (analyse
statique, non observé) :

| Bloc | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Octets | 2 | 11 | 9 | 4 | 6 | 7 | 45 | 4 |
| Offsets | 0-1 | 2-12 | 13-21 | 22-25 | 26-31 | 32-38 | 39-83 | 84-87 |

Les blocs 1 à 6 (masque `3F`) font 40 octets avec le type : tous les `0x06` observés (`4_Firmware/traces/sy135-2026-09-20-dump05.txt`
ligne 11 ; `traces/sony-2.txt` ; `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 31). weiziqian (`docs/msg_0x06.md`) trouve le même
cœur de 39 octets, un cœur de 88 octets dans un mode Yongnuo, et un appendice qui commence à
l'offset 39.

**Champs.**

| Offset | Champ | Preuve |
|---|---|---|
| 0 | drapeaux | ci-dessous |
| 1 | sens : bit 1 = position croissante, bit 2 = décroissante, 0 = immobile | Sony FE 24-105 G : `04` vers une cible plus basse, `02` vers une plus haute (`traces/195_sony.txt` lignes 37 et 51) ; Tamron F051 et Samyang AF 135 (analyse statique, non observé) ; non lu par notre carte |
| 2-3 | position, pas moteur | **contesté**, ci-dessous et § 11 ; lu par notre carte comme la position (`lens_rx.c`, `pos`) |
| 7-8 | limite basse de mise au point, pas moteur | Samyang AF 135 : 13873 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 11) ; Sony FE 24-105 G : 16111, 15265 ou 15331, selon le zoom (`traces/195_sony.txt` lignes 37 et 133 ; `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 127) ; lu par notre carte |
| 9-10 | limite haute de mise au point | 30738 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 11) ; 17490, 21068, 21086 (mêmes lignes) ; lu par notre carte |
| 20-21 | position du codeur à l'instant | Tamron F051 (analyse statique, non observé) ; weiziqian, CERTAIN ; Sony FE 24-105 G ci-dessous |
| 25 | état de l'entraînement de la mise au point | weiziqian, sur une bague TECHART seulement |
| 26-27 | distance du sujet | weiziqian : remplie par les objectifs Sony, nulle sur les objectifs Yongnuo |
| 32-38 | sept échantillons signés de la vitesse de mise au point | weiziqian (`docs/msg_0x06.md`, firmware Yongnuo ; PROBABLE pour Sony) ; Sony FE 24-105 G : non nuls en mouvement, nuls au repos (`traces/195_sony.txt` lignes 51, 58, 67) |
| 39 … | messages accolés | § 7.6.1 |

**Offset 0.** Samyang AF 135 : bits 0-2 = 2 ; bit 5 = à la limite logicielle haute ou au-dessus,
bit 6 = à la limite basse ou en dessous ; les bits 3 et 4 comparent la position à deux autres seuils
(analyse statique, non observé). Tamron F051 : bits 0-2 = 1 ou 2 tant que le moteur de mise au point
est en service, 0 sinon ; bits 3-4 = limites logicielles, bits 5-6 = butées mécaniques (analyse
statique, non observé). Sony FE 24-105 G : `82` à l'intérieur de sa plage, `92` à la limite basse,
`8A` à la limite haute (`traces/195_sony.txt` lignes 37, 51, 58) ; les bits de limite suivent les
offsets 2-3, pas 20-21 (ligne 37 : 2-3 à la limite, 20-21 non). weiziqian (Yongnuo) : bit 4 à moins
de 32 pas de la limite basse, bit 3 de la limite haute. Notre carte ne le lit pas.

**Position : offsets 2-3 et 20-21.**

- Au repos, ils sont égaux ou à un pas l'un de l'autre : Samyang AF 135, 14623 et 14623 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 11) ; Sony
  FE 24-105 G, 15555 et 15554 (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 127).
- Pendant un mouvement, ils diffèrent. Sony FE 24-105 G, 20 ms après `1D EF 3E 00 00` (cible
  16111) : offsets 2-3 = 16111, la cible ; offsets 20-21 = 16334 (`traces/195_sony.txt` lignes 36-37).
  Après `1D 00 00 00 00` : offsets 2-3 = 15331, la limite basse, aussitôt ; offsets 20-21 = 15554,
  puis 15330 une seconde plus tard (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` lignes 408,
  416, 430).
- Tamron F051 : 2-3 = la position commandée de deux ticks plus tôt ; 20-21 = le codeur échantillonné
  à la trame (analyse statique, non observé). Samyang AF 135 : 2-3 = sa position (analyse statique,
  non observé). weiziqian (firmware Yongnuo) : 2-3 = la position une trame en avance, bornée par la
  cible ; 20-21 = la position à l'instant.
- Les positions croissent vers la distance minimale sur le Samyang AF 135 et le Tamron F051 (analyse
  statique, non observé) et sur les objectifs du Google Doc (« value increases as focus position moves
  closer »).
- Notre carte lit 2-3 comme la position, pour ses mouvements, son test d'immobilité et ses limites
  (`lens_rx.c`, `pos` ; `motion.c` ; `still.c`). Contesté, et contredit par la trace Sony ci-dessus,
  § 11.

**Limites.** Notre carte resserre chaque limite publiée de 5 pas quand elle la lit, et ne vise jamais
au-delà (décision humaine : sur le Sony, un mouvement est resté bloqué juste après avoir atteint la
butée ; `lens_rx.c`, `LIMIT_MARGIN`). Le Sony FE 24-105 G publie des limites qui suivent le zoom
(lignes ci-dessus).

Notre carte ne lit un `0x06` que s'il a au moins 12 octets (offsets 0-10), après le démarrage de la
boucle (`lens_rx.c`, `MIN06`).

#### 7.6.1 Messages accolés au `0x06`

| Message | Octets | Sens |
|---|---|---|
| `1C v` | 2 | arrêt effectué (§ 7.4.1) |
| `1D v` | 2 | acquittement du `0x1D` (§ 7.4.2) |
| `1F v` | 2 | acquittement du `0x1F` |
| `22 vL vH`, `2E vL vH` | 3 | résultats de conversion (§ 7.4.4) |
| `3C d 00 00` | 4 | le `0x3C` a atteint sa limite (§ 7.4.5) |

- **Place.** Après le `0x06` dans sa trame : Sony FE 24-105 G (`traces/195_sony.txt` ligne 37 ;
  `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 116) ; Samyang AF 135 et Tamron F051
  (analyse statique, non observé) ; weiziqian (appendice à l'offset 39). **Avant** le `0x06` : le Sony
  28-70 avec un NEX-7 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 371, 451, 459 : `1D 00 06 82 …`).
- **Combien.** Samyang AF 135 : trois au plus par trame ; un quatrième `1C` ou `3C` attend la trame
  suivante, un quatrième parmi `1D`, `1F`, `22`, `2E` est perdu ; plusieurs fins du même genre avant
  un `0x06` donnent un seul acquittement (analyse statique, non observé).
- **Notre carte** cherche `1D` et `1C` (valeur quelconque) à partir de l'offset 39, deux octets à la
  fois (`lens_rx.c`, la boucle sur `f->msg` dans `lens_rx_frame()`, à partir de `BSK_FLOW_LEN06`,
  `include/bsk_flow.h`). Contesté, § 11 : les acquittements `22`, `2E` et `3C` ne font pas deux octets.
  Elle lit une trame par son premier message, si bien qu'une trame qui commence par `1D 00` n'est pas
  lue comme un `0x06` (§ 11).
- weiziqian (`docs/msg_0x06.md`) : l'appendice est un événement `[code][parameter]`, et les codes ne
  sont pas partagés entre fabricants (TECHART et Yongnuo divergent sur `0x1F`).

### 7.7 `0x07` — identité (B→L 2 octets, L→B 35 octets, classe 2)

Requête `07 00`. Réponse, offsets 0-33 :

| Offset | Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 12) | Sony FE 24-105 G (`traces/sony.txt` ligne 13) | Sens |
|---|---|---|---|
| 0 | `01` | `01` | weiziqian : `01` sur les natifs, `02` sur les bagues, CERTAIN |
| 1-2 | `03 70` | `07 60` | bit 1 de l'offset 1 = peut passer à 1,5 Mbaud (Tamron F051, § 5 ; analyse statique, non observé) ; `03 70` est partagé par douze Samyang et le Tamron F051, il n'identifie donc aucun fabricant (analyse statique, non observé) |
| 3-4 | `01 00` | `01 00` | inconnu |
| 5-6 | `01 05` | `03 01` | la version du firmware sur le Samyang AF 135 (1.05, que répond aussi son canal de service, `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 43) ; pas la version sur le Tamron F051 (`01 03` pour 3.01 ; analyse statique, non observé) |
| 7 | `00` | `17` | inconnu |
| 8 | `00` | `A0` | weiziqian : `A0` sur chaque appareil qu'il a mesuré ; le Samyang AF 135 envoie `00` |
| 9-10 | `08 00` = 8 | `25 80` = `0x8025` | **LensType2**, le modèle de l'objectif, u16 (weiziqian : « Sony lens ID », CERTAIN) ; Tamron F051 `0xC134` (analyse statique, non observé) |
| 15-18 | `60 92 86 5E` | `60 92 86 5E` | constant (weiziqian, CERTAIN) |

- Notre carte lit les offsets 0-1 et 9-10 pour construire la clé de son repère de mise au point
  enregistré, et LensType2 pour reconnaître un Samyang (`lens_rx.c`, `lens_rx_id()` ; `init.c`,
  `init_recognize()`). Elle ne lit le `0x07` que comme réponse de son init.
- *Désaccord.* weiziqian (`docs/msg_0x07.md`) : les ID E-mount natifs sont ≥ `0x8000`, et c'est la
  plage qui pourrait trancher. Le Samyang AF 135 est un natif (offset 0 = `01`) d'ID 8 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 12).

### 7.8 `0x08` — le grand descripteur (B→L 9 octets, L→B 202 octets, classe 2)

**Requête** : l'offset 0 est un ensemble de drapeaux ; les offsets 1-7 diffèrent d'un boîtier à
l'autre.

| Boîtier | Requête | Source |
|---|---|---|
| NEX-7 | `08 C0 21 00 00 33 09 62 02` | `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-clocks-and-sync-lines.txt` ligne 51 |
| A6000, a9 II | offset 0 `C2`, `C6` | weiziqian (`docs/msg_0x08.md`) |
| notre carte | `08 06` + 7 × `00` à un Samyang reconnu, `08` + 8 × `00` sinon | `init.c`, `body08_flags()` |

- Samyang AF 135 : les bits 1 et 2 de l'offset 0 changent ce qu'il publie et la façon dont il
  applique sa propre configuration de commutateur (bit 2 = « boîtier moderne ») ; Tamron F051 : le
  bit 7 choisit entre deux jeux de valeurs qu'il publie dans le `0x06` (analyse statique, non
  observé ; `samyang.md`, `tamron.md`).
- weiziqian : le bit 7 de l'offset 1 décide si l'objectif remplit les offsets 9-10 de ses `0x28` et
  `0x35`.

**Réponse**, offsets 0-200. Offsets 0-1 = l'ouverture la plus grande, offsets 2-3 = la plus petite,
en codes d'ouverture (§ 8.1) :

| Objectif | Offsets 0-3 | Lu comme | Preuve |
|---|---|---|---|
| Samyang AF 135 F1.8 | `BF 11 00 19` | f/1.8 à f/22.6 | `4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 15 |
| Sony FE 24-105 G F4 | `05 14 00 19` | f/4.0 à f/22.6 ; les offsets 0-1 de son `0x05` lisent `0x1405` à pleine ouverture | `traces/sony.txt` ligne 19 ; `traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 125 |

Notre carte se sert de cette plage pour borner l'ouverture qu'elle demande, et ignore une plage hors
des codes `0x0E00`-`0x2000` (`lens_rx.c`, `ap_min`, `ap_max`, `ap_known()` ;
`4_Firmware/include/bsk_contract.h`, `BSK_AP_CODE_MIN`, `BSK_AP_CODE_MAX`).

- *Désaccord.* weiziqian (`docs/msg_0x08.md`) : les offsets 0-1 « equal the lens's focus position »,
  PROBABLE. Ses propres valeurs sont des ouvertures : `bd 13` = 5053 = f/3.65, le SELP1650 à sa plus
  grande ouverture (son `docs/msg_0x03.md`), et `00 13` = f/2.83 sur la LM-EA9 (son
  `docs/msg_0x05.md`). Le nôtre repose sur les deux traces ci-dessus.

### 7.9 `0x09` (B→L 5 octets, L→B 12 octets, classe 2)

Requête `09 00 00 00 00` (NEX-7, notre carte). Réponse : tout à zéro du Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 23) ;
`09 00 … 00 FD FF` du Sony 28-70 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 18) ; `09 10 00 …` du Sony FE
24-105 G (`traces/sony.txt` ligne 26) ; `10 00 … FD FF` d'un SELP1650 et tout à zéro d'un SEL55210
(weiziqian `docs/msg_0x09.md`). Sens
inconnu. Le Tamron F051 répond une constante (analyse statique, non observé). Notre carte n'en lit
que la présence, et l'exige (§ 6.1).

### 7.10 `0x0A` — disposition et commutation du flux (B→L 17 octets, L→B 17 octets, classe 2)

**Requête**, 16 octets de masques :

| Offset | Contenu |
|---|---|
| 0-2 | les blocs du `0x05` : bit *k* de la valeur petit-boutiste mis ⇒ le bloc *k* + 1 est envoyé (§ 7.5) |
| 8 | les blocs du `0x06` : bit *k* ⇒ bloc *k* + 1 (§ 7.6) |
| 3-7, 9-15 | à zéro dans toute requête vue |

Sources : le Tamron F051 construit ses `0x05` et `0x06` à partir de ces masques, et son propre masque
de capacités est `FF FF 03 00 00 00 00 00 FF 00 …`, soit 18 blocs `0x05` et 8 blocs `0x06` ; le
Samyang AF 135 recalcule les deux longueurs à partir des masques à chaque `0x0A` (analyse statique,
non observé). Les longueurs observées après `FF 7F … 3F` sont exactement les blocs 1-15 et 1-6
(§ 7.5, § 7.6), sur trois objectifs de deux fabricants.

| Requête | Effet |
|---|---|
| `FF 7F 00 00 00 00 00 00 3F 00 …` | le flux utilisé par le NEX-7, l'A6000 et notre carte ; `0x05` de 97 octets, `0x06` de 40 octets |
| tout à zéro | pas de flux (extinction du NEX-7, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 462-465) |

**Réponse** : la requête, inchangée, du Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 38-39), du Sony FE 24-105 G
(`traces/sony.txt` lignes 31-32) et du Sony 28-70 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 23-24 et 462-463). Le
Tamron F051 répond la requête combinée par ET avec son masque de capacités, ce qui pour
`FF 7F … 3F` redonne la requête (analyse statique, non observé).

**Ce qu'il fait à l'objectif.**

- Il démarre le flux quand un masque n'est pas nul et l'arrête quand tous sont nuls (§ 6.2 ; `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt`
  lignes 24-28 et 462-465).
- Samyang AF 135 : pendant qu'il le sert, l'objectif suspend le flux, **arrête les deux moteurs et
  annule un `0x1D` en cours sans acquittement**, recalcule la disposition, répond, puis relance le
  flux si un masque n'est pas nul ; 200 ms au plus (analyse statique, non observé).
- Tamron F051 : le premier `0x0A` fait passer l'objectif de sa phase d'init à sa phase de flux, le
  suivant l'y ramène ; la disposition est fixée par le premier et jamais recalculée (analyse statique,
  non observé ; `tamron.md`).
- **Un boîtier ne doit donc jamais envoyer de `0x0A` pendant une session qu'il veut garder.** Notre
  carte l'envoie à la fin de l'init, et une fois comme réinitialisation douce d'un `0x01` muet
  (§ 6.1) ; jamais renvoyé (`init.c`, `idempotent()`).
- *Désaccord.* weiziqian (`https://github.com/weiziqian/E-mount-protocol-RE/blob/main/docs/msg_0x0A.md`) :
  « init echo », « plausibly a link test », PROBABLE ; « what the request constant `ff 7f … 3f` encodes,
  if anything », ouvert. Le nôtre repose sur les longueurs observées pour les masques utilisés, sur le
  flux qui démarre et s'arrête avec lui (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 24-28, 462-465), et sur l'analyse statique des deux
  fabricants.

### 7.11 `0x0B` (B→L 3 octets, L→B 3 octets, classe 2)

Requête `0B 60 00`. Réponse `0B 60 00` du Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 21), du Sony FE 24-105 G
(`traces/sony.txt` ligne 24) et du Sony 28-70 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 16) ; `60 20` d'un SELP1650
(weiziqian `docs/msg_0x0B.md`). Les deux fabricants répondent `0B <offset 0 of the request> 00`
(analyse statique, non observé). Sens de l'offset 1 inconnu. Notre carte exige la réponse (§ 6.1).

### 7.12 `0x0C` — changement de vitesse

§ 5.

### 7.13 `0x0D` — cadence de trame (B→L 2 octets, L→B 2 octets, classe 2)

- Offset 0 de la requête = la cadence de VD : `00` = 60 Hz (NEX-7, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 19 ; notre carte, `init.c`,
  `INIT0D`). Sur le Samyang AF 135, d'autres valeurs choisissent 50 ou 48 Hz (analyse statique, non
  observé ; `samyang.md`).
- Réponse : `0D 01` du Samyang AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 25), du Sony FE 24-105 G (`traces/sony.txt` ligne
  28) et du Sony 28-70 (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 20) ; `0D 00` du Tamron F051 (analyse statique, non
  observé).
- *Désaccord.* weiziqian (`docs/msg_0x0D.md`) : chaque appareil répond `01`, sens inconnu. Le `00` du
  Tamron F051 est seulement statique.
- Notre carte exige la réponse, pas sa valeur (§ 6.1).

### 7.14 `0x10` — prise de références (B→L 2 octets, L→B 2 octets, classe 2, réponse différée)

- Offset 0 de la requête : **bit 2 = diaphragme, bit 3 = mise au point** (les deux fabricants) ;
  bit 0 = un troisième module sur le Tamron F051 (analyse statique, non observé). Les boîtiers
  envoient `10 1F` (NEX-7, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 21 ;
  A6000 aux natifs, weiziqian), `10 3F` (A6000 à une bague Viltrox, weiziqian `docs/msg_0x10.md`).
  Notre carte envoie `10 1F` à l'init et `10 08`, mise au point seule, quand elle prend elle-même les
  références de la mise au point (`session.c`, `HOME10`).
- L'objectif cherche ses références mécaniques et **ne répond qu'à la fin** : Samyang AF 135 675 ms
  (`4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 27-35) ; Sony FE 24-105 G 214 ms (`traces/sony.txt` lignes 29-30), et 460 ms pour un
  `10 08` (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` lignes 115-118) ; Sony 28-70 583 ms
  (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 21-22).
- Réponse `10 00`. Le Tamron F051 répond `10 01` quand un de ses modules signale une erreur ; le
  Samyang AF 135 répond `10 00` même après une prise de références de la mise au point ratée, et pas
  du tout après un second échec du diaphragme ni quand ni le bit 2 ni le bit 3 n'est mis (analyse
  statique, non observé). Notre carte lit `10 01` comme une prise de références ratée et s'arrête
  (`lens_rx.c`, `lens_rx_home_failed()` ; `session.c`, `E_HOME_FAILED`).
- Un `0x10` reçu pendant une prise de références la relance, chez les deux fabricants (analyse
  statique, non observé).
- weiziqian donne le sens de l'échange comme UNKNOWN (`docs/msg_0x10.md`).

### 7.15 `0x16` — extinction (B→L 2 octets, L→B 2 octets, classe 2)

- NEX-7 : `16 01`, réponse `16 00` 549 ms plus tard, après `0A 00 … 00` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 462-465).
- Samyang AF 135 : met son diaphragme à une position de repos, attend l'arrêt des deux moteurs (sans
  délai), répond `16 00`, ferme son port série, attend qu'une de ses lignes d'entrée reste basse
  pendant 50 ms, puis dort jusqu'à la poignée de main de réveil (§ 2). Tamron F051 : `16 00` aussitôt.
  (Analyse statique, non observé.) Ce que chaque fabricant fait d'autre sur
  `0x16` est dans `samyang.md` et `tamron.md`.
- Notre carte ne l'envoie jamais (§ 6.3).
- *Désaccords* avec weiziqian (`docs/msg_0x16.md`) :
  - la réponse « is the request frame sent straight back » ; le Sony 28-70 répond `16 00` à `16 01`
    (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 464-465), et les deux fabricants répondent `16 00` (analyse statique, non observé) ;
  - un a9 II ne coupe l'alimentation qu'une fois que l'objectif a aussi « driven a logic line high »,
    contact inconnu. Dans le Samyang AF 135, aucune ligne de ce genre n'apparaît : après sa réponse,
    il ferme son port série et attend qu'une ligne d'entrée reste **basse** (analyse statique, non
    observé). Quel contact c'est n'est pas établi.

### 7.16 `0x17` — erreur spontanée (L→B, 3 octets, classe 3)

Envoyé par les deux fabricants sur une défaillance interne : le Samyang AF 135 sur un second échec de
prise de références du diaphragme ou de la mise au point et sur un arrêt non obtenu en 1,2 s ; le
Tamron F051 sur un événement interne (analyse statique, non observé). Jamais vu sur une trace ici.
Notre carte l'ignore.

### 7.17 `0x1B` — ordre d'ouverture (B→L 6 octets, L→B 11 octets, classe 2)

**Il pilote le diaphragme**, pas la mise au point : Samyang AF 135 et Tamron F051 (analyse statique,
non observé) ; weiziqian (`docs/msg_0x1B.md`) : « the aperture command ».

**Requête**, lue de la même façon par les deux fabricants (analyse statique, non observé) :

| Offset | Champ |
|---|---|
| 0-1 | code d'ouverture (§ 8.1), premier |
| 2-3 | code d'ouverture, second |
| 4 | bit 7 : 0 = la cible est aux offsets 0-1, 1 = elle est aux offsets 2-3 ; bits 0-6 non lus |

La même règle que les offsets 3-6 du `0x03` et le bit 7 de son offset 7 sur le Tamron F051 (§ 7.3).

**Réponse**, offsets 0-9 (analyse statique, non observé) :

| Offset | Samyang AF 135 | Tamron F051 |
|---|---|---|
| 0-1 | un code d'ouverture : la cible réglée avant cet ordre, plus 1 quand cette cible égale l'ouverture la plus grande de sa réponse `0x08` ; l'objectif l'écrit aussi dans les offsets 0-1 de son `0x05` | l'ouverture courante, une copie des offsets 0-1 de son `0x05` |
| 2-3 | le même code, écrit aussi dans les offsets 2-3 du `0x05` | une copie des offsets 2-3 du `0x05` |
| 4 | une copie de l'offset 4 du `0x05` | une copie de l'offset 4 du `0x05` |
| 5-6 | des copies des offsets 5 et 6 du `0x05` | les offsets 0-1 moins la cible de cet ordre, signé |
| 7 | `FF` | octet bas des offsets 15-16 du `0x05` |
| 8 | `FF` | octet bas des offsets 13-14 du `0x05` |
| 9 | bits 1-2 mis ; bit 0 = bit 0 de l'offset 8 du `0x05` (ouverture au repos, § 7.5) | bits 0-2 = bits 0-2 de l'offset 8 du `0x05` ; bits 3-7 = 0 |

- **Quand.** Samyang AF 135 : aussitôt, avant que le diaphragme n'arrive. Tamron F051 : seulement
  avant le premier `0x0A` ; la réponse est différée jusqu'à ce qu'une condition sur le diaphragme soit
  remplie, dont le sens n'est pas établi (analyse statique, non observé).
- weiziqian (`docs/msg_0x1B.md`) montre la réponse d'une bague TECHART, `00 12 00 12 00 00 00 0A 0A 01` :
  l'ouverture aux offsets 0-1, répétée en 2-3, comme ici.
- *Désaccord.* weiziqian liste des octets de requête jusqu'à l'offset 9 (« `pl[2..9]` purpose
  unknown ») ; les deux fabricants prennent 5 octets après le type, et un `0x1B` plus long décalerait
  le pavage de la trame (§ 4). Le nôtre est seulement statique.
- Notre carte ne l'envoie jamais : elle pilote le diaphragme par les offsets 3-6 du `0x03` (§ 7.3).

### 7.18 `0x34` — déplacer la mise au point (B→L 24 octets, L→B 24 octets, réponse en classe 2)

Un mouvement de mise au point dont la réponse est une trame à part entière, pas un acquittement dans
le `0x06`. Les deux objectifs le listent dans leur `0x01` (§ 7.1).

**Requête** (analyse statique, non observé, les deux fabricants) :

| Offset | Champ |
|---|---|
| 0-1 | valeur, u16 : une cible, ou un déplacement signé en mode relatif |
| 2 | non lu |
| 3 | drapeaux, la disposition du `0x1D` (§ 7.4.2) : bits 0-1 unité (0 pas, 2 multiples d'une unité de l'objectif, 3 unité de distance Sony ; 1 refusée), bit 2 relatif, bits 6-7 côté d'arrivée. Le bit 3 et les bits 4-5 ne sont pas lus |
| 4 | une borne, lue différemment par les deux fabricants (ci-dessous) |
| 5-22 | non lus |

**Offset 4.**

- Samyang AF 135 : une cible absolue est ramenée à moins de offset 4 × 384 / 17 pas de la position
  courante ; un déplacement relatif n'est pas borné (analyse statique, non observé).
- Tamron F051 : une durée en millisecondes. L'objectif compte combien de trames entières de 16 667 µs
  elle couvre et indique dans sa réponse où sera la mise au point après elles ; le mouvement lui-même
  va jusqu'à la cible complète (analyse statique, non observé).

**Réponse**, offsets 0-22 (analyse statique, non observé) :

| Offset | Samyang AF 135 | Tamron F051 |
|---|---|---|
| 0 | `00` | un état de la conversion d'unité, sens non établi |
| 1-2 | la valeur de la requête, inchangée | la position que la mise au point aura atteinte après la durée de l'offset 4, dans l'unité de la requête ; moins d'une trame : la position courante (absolu) ou 0 (relatif) |
| 3-22 | `00` | `00` |

- **Quand.** La réponse part dès que le mouvement est lancé, pas quand il se termine. Le Samyang AF 135
  le lance à son prochain traitement de trame (le prochain `0x04` pendant le flux) ; le Tamron F051 ne
  sert `0x34` qu'avant le premier `0x0A`. Sur le Samyang AF 135, une unité refusée (1) reçoit la même réponse, et rien ne bouge.
  Sur le Samyang AF 135, un `0x34` change aussi le profil de vitesse des `0x1D` qui suivent (analyse
  statique, non observé ; `samyang.md`).
- Notre carte ne l'envoie jamais.
- *Désaccord.* weiziqian (`docs/msg_0x34.md`) : une réponse de 32 octets d'une bague TECHART,
  `… 52 03 52 03 …` (850 deux fois), « the last exit-pupil-distance candidate », sens et classe
  inconnus. Le nôtre est seulement statique.

### 7.19 `0x3F` — nom (B→L 2 octets, L→B 66 octets, classe 2)

- Requête `3F 00` ; le Tamron F051 ne lit pas l'offset 0 (analyse statique, non observé).
- Réponse : offset 0 = `00` (Samyang AF 135, analyse statique, non observé ; Sony FE 24-105 G,
  `traces/sony.txt` ligne 15) ou non écrit (Tamron F051, analyse statique, non observé) ; le nom en
  ASCII à partir de l'offset 1, complété par des zéros : `FE 24-105mm F4 G OSS` (`traces/sony.txt`
  lignes 15-16), `SAMYANG AF 135mm F1.8`, `E 24mm F2.8 F051` (analyse statique, non observé).
  weiziqian : 65 octets de charge utile avec un `00` en tête (`docs/msg_0x3F.md`).
- Tous les objectifs ne l'ont pas : le Tamron A046 répond un `0x02` (analyse statique, non observé).
  Le Tamron F051 n'y répond qu'avant le premier `0x0A`. L'A6000 ne le demande jamais, l'a9 II le
  demande entre `0x0B` et `0x08` (weiziqian).
- Notre carte le demande juste après le `0x07`, lit 64 octets au plus, s'arrête au premier zéro,
  retire les espaces de fin, et écarte le nom entier sur un octet hors de `0x20`-`0x7E` ou un `"`
  (`lens_rx.c`, `name_3f()`). Le nom est aussi l'un des moyens par lesquels elle reconnaît un Samyang
  (`init.c`, `init_recognize()`).

### 7.20 Messages qu'un boîtier ne doit pas envoyer

| Type | Pourquoi |
|---|---|
| `0x14`, `0x15` | le chemin de mise à jour du firmware. Samyang : `0x14` écrit un drapeau de mise à jour dans la mémoire non volatile de l'objectif et le redémarre dans son chargeur d'amorçage après 3 s. Tamron F051 : `0x14` saute à un second point d'entrée et ne revient jamais ; `0x15` prend un bloc de 1032 octets. L'objectif quitte le protocole décrit ici (analyse statique, non observé). |
| `0x16` | met l'objectif en veille ; sur un modèle Samyang, il écrit aussi dans la mémoire de l'objectif (analyse statique, non observé ; `samyang.md`) |
| `0x0C` | un changement de vitesse irréversible (§ 5) |
| un type dont l'objectif n'a pas la taille | bloque un Samyang jusqu'à ce qu'on coupe son alimentation (§ 4) |
| `0x40` | le canal de service Samyang, `samyang.md` |

Notre carte n'envoie que `0x01 03 04 07 08 09 0A 0B 0D 10 1C 1D 3F`, et `0x40` à un Samyang reconnu
avec une liste de sous-commandes (`4_Firmware/include/bsk_bench_core.h` ;
`4_Firmware/components/bench_core/bench_core.c`, `listed_size()`, `svc_allowed()`). La garde et ses
raisons sont dans `bench_core.c`.

### 7.21 Autres types

| Type | Tailles (B→L / L→B) | Ce qu'on sait |
|---|---|---|
| `0x19` | 2 / 2 | réponse `19 00`, aussitôt sur le Samyang AF 135, différée sur le Tamron F051 (analyse statique, non observé) ; weiziqian : inconnu |
| `0x1E` | 5 / — | Samyang AF 135 : répond `1E 00` en classe 1 (analyse statique, non observé) |
| `0x26` | 2 / 5 | réponse `26 00 00 00 00` sur le Samyang AF 135 (analyse statique, non observé) |
| `0x28` | 2 / 36 | weiziqian : un porteur des lignes optiques et de la focale (`docs/msg_0x28.md`) |
| `0x35` | 2 / 40 | weiziqian : un porteur des lignes optiques (`docs/msg_0x35.md`) |
| `0x3A`, `0x3B` | 24, 8 / 24, 492 | une lecture par bloc d'une table, réponses en classe 3 (analyse statique, non observé) |
| `0x3D` | 24 / 64 | l'a9 II le demande à l'init (weiziqian `docs/msg_0x3D.md`) ; contenu inconnu |
| `0x3E` | 9 / 12 | inconnu |

---

## 8. Codages

### 8.1 Code d'ouverture

`code = 256 × (Av + 16)`, avec `Av = 2 × log2(N)` pour f/N ; `0x1000` = f/1.0, chaque tiers de
diaphragme ajoute environ 85. Exemples : `0x11B2` = f/1.8, `0x11BF` ≈ f/1.8, `0x1405` = f/4.0,
`0x1900` = f/22.6. Sources : notre code (`4_Firmware/components/session/lens_rx.h`, commentaire de
`ap` ; `4_Firmware/components/host/host.c`, la conversion en f/ ; `ring.c`, `THIRDS`) ; weiziqian
(`docs/aperture_value.md`) : `256·AV + 4096`, la même formule. Utilisé par les offsets 3-6 du `0x03`,
les offsets 0-3 et 17-18 du `0x05`, les offsets 0-3 du `0x08`, le `0x1B`. Notre carte convertit les
codes de `0x0E00` (f/0.5) à `0x2000` (f/256) et traite tout autre code comme une absence d'ouverture
(`bsk_contract.h`).

### 8.2 Position de mise au point

Pas moteur de l'objectif, dans sa propre plage : offsets 2-3, 7-10 et 20-21 du `0x06`, et `0x1D` en
unité 0. Il n'y a ni origine ni échelle communes : 13873-30738 sur le Samyang AF 135, 15265-21068 sur
le Sony FE 24-105 G à une position de zoom (§ 7.6). Notre carte ne suppose aucune plage : elle
utilise ce que publie le `0x06` (`session.c`, commentaire d'en-tête ; `lens_rx.c`).

### 8.3 Unité de distance Sony

Utilisée par les offsets 20-21 du `0x05`, par le `0x1D` en unité 3, et par les conversions
`0x22`/`0x2E`.

- `0x0700` = infini, décroissante vers la distance minimale (Tamron F051, Samyang AF 135 ; analyse
  statique, non observé).
- weiziqian (`docs/msg_0x05.md`, `docs/autofocus.md`) : `384 + 64 × log2(D)`, D en mètres : 1 m = 384,
  chaque doublement ajoute 64, CERTAIN sur un Voigtländer dont il reproduit les repères de distance.
  Avec cette formule, le 295 du Sony FE 24-105 G à la distance minimale (§ 7.5) fait 0,38 m.
- L'offset 23 du `0x05` est une échelle plus grossière de la même distance, 255 à l'infini (§ 7.5).

### 8.4 Focale

Dixièmes de millimètre : offsets 24-25, 26-27 et 81-82 du `0x05` (§ 7.5).

---

## 9. Où nous divergeons des sources publiques

Chaque désaccord sur un message commun, avec l'endroit où il est argumenté. « W » est weiziqian,
`https://github.com/weiziqian/E-mount-protocol-RE` ; « G » est le Google Doc.

| Sujet | Source publique | Le nôtre | Notre base | § |
|---|---|---|---|---|
| `0x0A` | W : un écho exact, plausiblement un test de lien | dispose et commute le flux ; arrête les moteurs Samyang et annule un `0x1D` ; bascule la phase du Tamron ; ne jamais le renvoyer | traces des longueurs et du flux ; code ; statique | 7.10 |
| drapeaux du `0x1D` | W : bits 0-2 mode, bit 3 ignoré, bits 4-7 inconnus | bits 0-1 unité, 2 relatif, 3 attente du cycle, 4-5 oscillation, 6-7 côté d'arrivée | statique | 7.4.2 |
| `0x1D` comme type | W : probablement une longueur de trame, pas un ID | un type de message, aiguillé comme tel | traces ; statique | 7.4.2 |
| `0x1D` remplacé | W : pas d'événement de fin | Samyang l'acquitte `1D 00` | statique ; code | 7.4.2 |
| offsets 0-1 du `0x08` | W : la position de mise au point | l'ouverture la plus grande ; 2-3 la plus petite | traces | 7.8 |
| offsets 2-3 du `0x06` | W : position une trame en avance | Tamron : position commandée ; trace Sony : égale à la cible aussitôt ; notre code la lit comme la position (contesté) | trace ; statique | 7.6, 11 |
| offset 60 du `0x05` | W : sens de la bague, non mis par les mouvements du boîtier ; G : drapeau de mise au point en mouvement | Samyang : drapeau de bague ; Tamron : compte signé de la bague ; notre code le lit comme un mouvement (contesté) | trace ; statique | 7.5, 11 |
| `0x05` 20-21 et 81-82 sur Sony | W : `0x0700` constant et zéro sur chaque objectif Sony | varient avec la mise au point sur le Sony FE 24-105 G | trace | 7.5 |
| `0x05` 24-27 | W : focales grand-angle et télé d'un zoom | les deux suivent le zoom sur le Sony FE 24-105 G | trace | 7.5 |
| `0x05` 30-31 | G : l'ouverture | suit 0-1 (W) ; l'ouverture est en 0-1 | traces ; code | 7.5 |
| classe 3 | W : classes 1 et 2 seulement ; G : « ?? » | la classe 3 existe pour `0x02`, `0x17`, `0x3A`, `0x3B` | statique | 3.3 |
| rebouclage de la séquence | W : à 256 | objectif : `0xEF` → 0 (comme G) ; boîtier NEX-7 : `0xEF` → `0x80` … `0x8F` → 0 | traces | 3.4 |
| `0x2F` | W : un indice de ligne auquel l'objectif réagit (Yongnuo) | sans effet sur Samyang et Tamron | statique | 7.4.6 |
| ID d'objectif | W : natifs ≥ `0x8000`, la plage pourrait trancher | le Samyang AF 135 natif a l'ID 8 | trace | 7.7 |
| réponse au `0x0D` | W : `01` partout | `0D 00` sur le Tamron F051 | statique | 7.13 |
| `0x34` | W : une réponse de 32 octets, candidat de pupille de sortie | un mouvement de mise au point de 24 octets | statique | 7.18 |
| requête `0x1B` | W : octets de charge utile jusqu'à l'offset 9 | 5 octets après le type : deux codes d'ouverture et un sélecteur | statique | 7.17 |
| champs du `0x1F` | W : bit 0 de l'offset 0 = forme centrée ; offsets 1-2, 8-10 inconnus | bits 0-1 de l'offset 0 = forme de la fenêtre ; rôles pour les offsets 1, 2, 8, 9 | statique | 7.4.3 |
| `0x22` | G : mouvement absolu du moteur | une conversion, rien ne bouge | statique | 7.4.4 |
| `0x0C` | W : sens inconnu | bit 0 de la réponse = vitesse acceptée | statique | 5 |
| les deux CS hauts | W : seulement au changement de vitesse | aussi pendant la poignée de main de mise sous tension | code ; traces | 1.4, 2 |
| CS délimite une trame | README de W : une trame par période de CS haut | LENS_CS ne délimite pas ; analyser par la longueur | code | 1.4 |
| réponse et ligne du `0x16` | W : la réponse est un écho ; l'objectif doit mettre une ligne au niveau haut | `16 00` à `16 01` ; pas de ligne de ce genre dans le Samyang AF 135 | trace ; statique | 7.15 |
| `0x4C`, `0x5A` | W : de vrais ID au-delà du bitmap | artefacts de la table Tamron | statique | `tamron.md` |

Les pages de weiziqian se contredisent par endroits (le sens du `0x1B` dans son `docs/msg_0x34.md`
face à son `docs/msg_0x1B.md`, par exemple) ; ce document suit la page consacrée à chaque message.

---

## 10. Travaux antérieurs

| Source | Ce qu'elle a publié en premier | Méthode |
|---|---|---|
| Fil DPReview, Entropy512, 2015 (`https://www.dpreview.com/forums/thread/3872069`) | la première sonde, des dumps et un décodeur | captures |
| Google Doc « Sony E Mount Lens Protocol », bostwickenator et Entropy512 (URL au § 1.1) | contacts, niveaux, UART, 1,5 Mbaud, trame et somme de contrôle, classes 1 et 2 (« ?? 0x03 »), remise à zéro de la séquence après `0xEF`, liste des messages, init et boucle d'un Voigtländer 15 mm, premiers champs des `0x05` et `0x06` | captures |
| sigrok-dumps (`https://github.com/EliasOenal/sigrok-dumps/tree/master/lens_mounts/sony_emount`) | captures logiques : A6000 avec SEL55210, SELP1650, une bague Viltrox | captures |
| Les outils d'Entropy512 (`https://github.com/Entropy512/emount_tools`, décodeur sur la branche `emount` de `https://github.com/Entropy512/libsigrokdecode`) | un décodeur sigrok ; les messages de mise au point `1C 1D 1F 22 2F 3C` et les sous-groupes des `0x05`/`0x06`, ces derniers issus du travail de Leegong sur le firmware | captures, et les tables de Leegong |
| Forum Dyxum, « E-mount electronic protocol reverse engineering » (sujet 119522), 2016-2021 | Leegong : tailles des messages jusqu'à `0x2C` lues dans un firmware de bague ; `0x1C` = arrêt, `0x1D` = déplacement | firmware |
| LexOptical (`https://github.com/LexOptical/E-Mount`, `https://github.com/LexOptical/E-Mount-Traffic-Samples`) | un émulateur d'objectif qui satisfait un NEX-7 ; des captures du NEX-7 avec quatre objectifs, avec et sans les lignes CS et VD | captures |
| weiziqian (`https://github.com/weiziqian/E-mount-protocol-RE`, MIT) | la description publique la plus complète : confiance par champ, règle du bitmap du `0x01`, ordres d'init de l'A6000 et de l'a9 II, cartes des champs des `0x03`/`0x04`/`0x05`/`0x06`, records de mise au point, appendice et échantillons de vitesse du `0x06`, codages de l'ouverture et de la distance, la ligne de mise hors tension du `0x16` | captures ; firmware Yongnuo et TECHART |

Ce que ce projet ajoute, à partir de ses propres captures, de son code et de ses analyses : la
classe 3 ; le `0x0A` comme disposition et commutation ; le bit de réponse du `0x0C` ; la cadence du
`0x0D` ; les bits du `0x10` ; les drapeaux du `0x1D` ; la place et les valeurs des acquittements ;
les traces du Sony FE 24-105 G des § 7.5 et § 7.6 ; et ce que chaque fabricant fait de chaque message
commun (§ 7, `samyang.md`, `tamron.md`). Là où ce document utilise un fait publié d'abord par l'une
de ces sources, il la nomme sur place.

---

## 11. Notre code : points contestés, et où une trace le contredit

Aucun de ces points n'est une défaillance démontrée : le Samyang AF 135 fonctionne avec ce code sur
le banc. Ils sont signalés, pas corrigés.

| # | Ce que fait notre code | Pourquoi c'est contesté | Éléments |
|---|---|---|---|
| 1 | prend l'offset 60 du `0x05` pour « l'objectif bouge », pour suivre un mouvement et juger l'immobilité (`motion.c`, `mv_frame()` ; `still.c`, `still()` ; `lens_rx.c`, `move`) | sur le Samyang AF 135 c'est un drapeau de bague (statique), sur le Sony un sens de bague non mis par les mouvements commandés (weiziqian) ; l'indicateur sur lequel weiziqian et le Tamron F051 s'accordent est le bit 6 de l'offset 22. Un geste sur la bague pendant un mouvement pourrait faire croire à la carte que le mouvement a commencé ou fini | **trace** : le Sony FE 24-105 G laisse l'offset 60 à `00` pendant un `0x1D` alors que le bit 6 de l'offset 22 est mis (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 414) |
| 2 | lit la position aux offsets 2-3 du `0x06` et teste l'arrivée par position = cible (`lens_rx.c`, `pos` ; `motion.c`) | le codeur est en 20-21 ; 2-3 est une prévision (weiziqian) ou une position commandée (Tamron, statique). Les deux coïncident au repos | **la trace contredit la lecture** : sur le Sony FE 24-105 G, 2-3 égale la cible 20 ms après l'ordre alors que 20-21 est à 223 pas (`traces/195_sony.txt` ligne 37), et saute aussitôt à la limite écrêtée (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 416). Ce que cela fait à notre temps d'arrivée sur cet objectif n'est pas mesuré |
| 3 | parcourt l'appendice du `0x06` deux octets à la fois (`lens_rx.c`, boucle dans `lens_rx_frame()`) | les résultats `22`/`2E` font 3 octets, `3C` 4 (statique ; weiziqian : 4 octets pour `3C`). Sans conséquence tant que la liste blanche n'envoie ni `22`, ni `2E`, ni `3C` (`bench_core.c`, `listed_size()`) | statique ; code |
| 4 | envoie l'offset 7 du `0x04` = `00` (`txn.c`, `m04` initial) | un A6000 envoie `1F` aux objectifs à ID E-mount (weiziqian `docs/msg_0x04.md`) ; effet sur le Sony inconnu | le NEX-7 envoie `00` au Sony 28-70 natif (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` ligne 29) |
| 5 | numérote ses trames d'init avec son compteur courant, pas 0 (`txn.c`, `seq_advance()`) | un vrai boîtier envoie 0 (weiziqian ; NEX-7, `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 15-23) | le Samyang AF 135 et le Sony FE 24-105 G y répondent (`traces/sony.txt` lignes 10-32) ; le Samyang ne le vérifie pas (statique) |
| 6 | lit une trame reçue par son premier message seulement (`lens_rx.c`, `lens_rx_frame()`) et cherche les acquittements après le `0x06` | **trace** : avec un NEX-7, le Sony 28-70 met `1D 00` **avant** son `0x06` (`https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/nex7-sony-28-70mm-at-70mm.txt` lignes 371, 451, 459) ; une telle trame ne serait pas lue comme un `0x06`, ni son acquittement trouvé. Le Sony FE 24-105 G le met après (`traces/195_sony.txt` ligne 37) | trace publique |
| 7 | prend un acquittement `1D` pour l'objectif qui déclare son mouvement fini : le mouvement passe en SETTLING, puis ARRIVED une fois la position des offsets 2-3 immobile (`motion.c`, `mv_frame()`, `mv_settling()`) | **trace** : le Sony FE 24-105 G acquitte dans le premier `0x06` après l'ordre, 20 ms plus tard, avec les offsets 20-21 encore à 223 pas de la cible ; la carte journalise `moving` et `settling` sur cette trame et `arrived` 316 ms plus tard (`traces/195_sony.txt` lignes 37-40). Où était le codeur à `arrived` n'est pas dans la capture | trace de banc |
| 8 | dit dans un commentaire que l'acquittement du `0x1C` par le Sony « is not established » (`motion.c`, commentaire de `stopped()`) | **trace** : le Sony FE 24-105 G répond `1C 00` (`traces/emount-bench-2026-09-29T18-12-13-937Z.txt` ligne 116). Le code accepte tout `1C`, son comportement est donc juste | trace de banc |
| 9 | reboucle sa séquence de `0xEF` à `0x00` (`txn.c`, `seq_advance()`) | le boîtier NEX-7 va `0xEF` → `0x80` … `0x8F` → `0x00` (§ 3.4) ; les objectifs rebouclent comme notre carte | trace publique |

---

## 12. Ce qui reste inconnu

- Ce qui décide de la tension de `LENS_POWER` (§ 1.1).
- Le sens des bits du `0x01` au-delà de l'offset 7 (§ 7.1), de la réponse au `0x09`, de l'offset 1 du
  `0x0B`, des offsets 3-4 et 7 du `0x07`.
- Le sens des offsets 0-1, 15, 16 du `0x03` et des offsets 6 et 10 du `0x04`.
- Ce que signifie la plage de séquence `0x80`-`0x8F` du NEX-7 (§ 3.4).
- Ce que le Tamron F051 fait de chaque champ du `0x1F` (il les découpe comme le Samyang AF 135), les
  unités de la vitesse et des longueurs de course du `0x1F`, et ce que signifie l'offset 0 de la
  réponse `0x34` du Tamron.
- Si le `1D 00` d'un objectif Sony veut jamais dire « arrivé » (§ 7.4.2), et quand le Sony FE 24-105 G
  considère un mouvement comme fini.
- La classe 3 sur un vrai fil : aucune trace ne la montre (§ 3.3).
- Le passage à 1,5 Mbaud sur une trace avec les lignes CS : aucune ici (§ 5).
- Les blocs du `0x05` au-delà du bloc 15 et du `0x06` au-delà du bloc 6 sur tout objectif observé
  (§ 7.5, § 7.6).
- Quelle commande du fût pilote les offsets 64 et 66 du `0x05` sur le Sony FE 24-105 G : la capture
  enregistre les valeurs, pas les gestes (§ 7.5).

---

## 13. Fichiers par marque

- `samyang.md` : ce que les objectifs Samyang font des messages communs au-delà de ce document (flux
  cadencé par la paire, prise de références pendant le flux, `0x0A` qui arrête les moteurs, drapeaux
  du `0x08`, cadences de trame du `0x0D`), le canal de service `0x40`, les écritures dans la mémoire de
  l'objectif et les exceptions que notre carte autorise.
- `tamron.md` : la session en deux phases du Tamron F051, les refus `0x02`, les réponses différées,
  `0x4C`/`0x5A`, les unités du `0x1D` qu'il refuse.
- `traces.md` : les captures citées sous la forme `traces/…`, publiées dans `7_Docs/E-Mount/traces/`.
- `provenance.md` : d'où vient chaque fait, et ce qui n'a pas été publié.
