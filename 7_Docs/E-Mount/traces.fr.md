# Les captures de banc — comment les lire

[English](traces.md)

## 0. Ce qu'est ce document

Un guide de lecture des captures que `protocol.md`, `samyang.md` et `tamron.md` citent sous la forme
`` `traces/<file>` line <n> ``. Avec lui, une capture se lit sans autre aide : ce qui a
produit chaque ligne, ce que veulent dire les champs, quel firmware tournait sur la carte, et quelles sections
des trois documents s'appuient sur le fichier.

**Ce qu'est une capture.** Chaque fichier de `traces/` est le journal de la page de banc du projet, une page web
qui parle à la carte par USB. La carte joue le boîtier ; un objectif est sur sa monture. La
page écrit une ligne par événement : les commandes qu'elle envoie, les réponses de la carte, les lignes du journal
de la carte, et ses propres messages. Une capture est ce journal, exporté par la page ou copié depuis elle.
Les octets montrés dans les lignes `* tx` et `* rx` sont des trames que notre carte a envoyées et reçues sur le
fil de l'objectif : **nos observations**, pas des octets tirés d'un firmware d'objectif (`provenance.md`).

Les onze fichiers sont publiés tels qu'ils ont été exportés : mêmes noms, mêmes octets, rien d'ajouté.
Les numéros de ligne que citent les documents en dépendent.

**Où était le code.** La page était `app/emount-bench.html` jusqu'au commit 52fc056, et elle est
`5_App/emount-bench.html` depuis. Le firmware de la carte existe en deux lignées dans l'historique de ce
dépôt :

- **v1** : `firmware/` jusqu'à ce que le commit f7780b9 le renomme `firmware_old/` ; il a depuis été archivé
  hors du dépôt. Sa dernière modification de code est le commit c96d3e2.
- **firmware2** : créé sous le nom `firmware2/` (son journal au commit 7552185, sa couche de commandes USB au
  commit d01ebf0), renommé `firmware/` par le commit 53fbed1, puis `4_Firmware/` par le commit 52fc056.
  C'est le firmware de ce dépôt aujourd'hui.

**Comment une capture est rattachée à un firmware.** Aucune capture ne nomme le build qui l'a produite. Chacune
est confrontée à l'historique : une forme de ligne vue dans la capture écarte tout commit
dont le code ne peut pas l'écrire, et un comportement vu dans la capture (une réponse, un octet que la carte
envoie) écarte les commits qui se comportent autrement. Ce qui reste est une **fenêtre** : « à partir de A,
avant B », c'est tout commit qui descend de A (A compris) et pas de B. Chaque forme de ligne de
la capture est ensuite prouvée à un commit choisi dans cette fenêtre (§ 2, § 3). La fenêtre est le
maximum que la capture établit : quand elle contient plusieurs commits, la capture ne peut pas les distinguer.
Les dates des commits d'une fenêtre ne bornent la date de la capture que si la carte a été flashée à partir de code
commité ; les captures ne le consignent pas, donc les dates du § 4 restent « non consignée » sauf si le fichier
lui-même en porte une.

**Horloges.** Deux horloges apparaissent sur une ligne :

- le préfixe de ligne `HH:MM:SS.mmm` est l'horloge de l'ordinateur qui fait tourner la page, en heure locale,
  prise quand la page a écrit la ligne (§ 2.1) ;
- le nombre qui suit un mot-clé du journal (`* tx 5531 …`, `* session 5403 …`) est l'horloge de la carte,
  en millisecondes depuis le démarrage de la carte (`firmware2/components/host/host_usb.c` au commit
  c9b674e, `clock_us()`, qui lit `esp_timer_get_time()` ; v1 : `firmware/components/link/link.c`
  au commit 7631eb6, `t_us / 1000`).

Les durées entre trames se lisent sur l'horloge de la carte : l'horloge de la page consigne quand la page a
écrit la ligne, pas quand la trame est passée sur le fil.

## 1. Les captures d'un coup d'œil

| Fichier | Lignes | Firmware de la carte | Fenêtre | Objectif | Date |
|---|---|---|---|---|---|
| `emount-bench-2026-09-28T17-45-01-034Z.txt` | 950 | v1 | à partir de e099498 (code v1 inchangé après c96d3e2) | Sony FE 24-105mm F4 G OSS | 2026-09-28 |
| `firmware1_ring.txt` | 160 | v1 | à partir de 75461fa, avant 9f90b7d | Samyang AF 135, firmware 1.05 | non consignée |
| `emount-bench-2026-09-29T18-12-13-937Z.txt` | 1548 | firmware2 | à partir de c9b674e, avant 5549081 | Sony FE 24-105mm F4 G OSS | 2026-09-29 |
| `sony_boutons.txt` | 832 | firmware2 | à partir de d01ebf0, avant 5f13a3e | Sony FE 24-105mm F4 G OSS | non consignée |
| `195_samyang.txt` | 1293 | firmware2 | à partir de d01ebf0, avant 5f13a3e | non nommé ; Samyang AF 135 d'après `samyang.md` | non consignée |
| `195_sony_boutons.txt` | 307 | firmware2 | à partir de c9b674e, avant 5f13a3e | Sony FE 24-105mm F4 G OSS | non consignée |
| `195_sony.txt` | 458 | firmware2 | à partir de 5549081, avant 2baff88 | Sony FE 24-105mm F4 G OSS | non consignée |
| `sony-2.txt` | 253 | firmware2 | à partir de 5f13a3e, avant c9ae37f | Sony FE 24-105mm F4 G OSS | non consignée |
| `firmware2_ring.txt` | 87 | firmware2 | à partir de 75a30de, avant a252911 | Samyang AF 135 F1.8 | non consignée |
| `sony.txt` | 1420 | firmware2 | à partir de 4cf8726, avant 5b333ee | Sony FE 24-105mm F4 G OSS | non consignée |
| `samyang.txt` | 89 | firmware, version 1.0 | à partir de 99809eb | Samyang AF 135 F1.8 | non consignée |

La fenêtre de `samyang.txt` est ouverte : ses formes sont toutes encore écrites au commit 111fda2, l'état
du dépôt à partir duquel ce document a été écrit (§ 4.11).

Le **commit de preuve** de chaque capture, auquel le § 2 et le § 3 prouvent ses formes de ligne : 7631eb6 pour
les deux captures v1 ; c9b674e pour `emount-bench-2026-09-29T18-12-13-937Z.txt`, `sony_boutons.txt`,
`195_samyang.txt` et `195_sony_boutons.txt` ; 5549081 pour `195_sony.txt` ; 75a30de pour
`sony-2.txt` et `firmware2_ring.txt` ; 4cf8726 pour `sony.txt` ; 99809eb pour `samyang.txt`. Chacun
se trouve dans la fenêtre de sa capture.

## 2. Formes des lignes

### 2.1 Lignes écrites par la page (toutes les captures)

Chaque ligne commence par l'horloge de la page, `HH:MM:SS.mmm`, puis une espace (`app/emount-bench.html` au
commit c9b674e, `addLine()` : `toLocaleTimeString('fr-FR')` et les millisecondes). La page garde
chaque ligne dans son export (les 20 000 dernières), lignes répétées comprises ; à l'écran, elle replie les répétitions
dans un compteur.

| Forme | Sens | Preuve |
|---|---|---|
| `> <commande>` | une commande que la page a envoyée à la carte (le `PROTOCOL.md` de l'époque). Les commandes de scrutation de la page elle-même ne sont pas écrites tant que sa case de scrutation n'est pas cochée : les captures ne montrent que les commandes de l'opérateur | `app/emount-bench.html` au commit c9b674e, `send()` |
| `ok…`, `er …` | la réponse de la carte à la commande du dessus, telle que reçue | `app/emount-bench.html` au commit c9b674e, `send()`, son `resolve` ; la réponse elle-même est celle de la carte (§ 3) |
| `* …` | une ligne du journal de la carte, transmise sans retouche (§ 3) | `app/emount-bench.html` au commit c9b674e, `onLine()` |
| `(réponse inattendue à « <cmd> », ignorée) <ligne>` | la carte a envoyé `<ligne>` pendant que la page attendait la réponse à `<cmd>`, et `<ligne>` n'avait pas la forme attendue ; la page l'a ignorée | `app/emount-bench.html` au commit c9b674e, `onLine()` et `expectFor()` |
| `[app] carte : protocole <v>` | la réponse de la carte à `v`, lue comme une version de protocole (pages d'avant le commit 5b333ee) ; les deux lignées de firmware répondent `1.3` jusque-là | `app/emount-bench.html` au commit c9b674e, `connect()` ; `firmware2/components/host/host.c` au commit c9b674e ; `firmware/components/pinefeat/host_pinefeat.c` au commit 7631eb6 |
| `[app] carte : firmware <v>` | la réponse de la carte à `v`, lue comme la version du firmware de la carte (pages à partir du commit 5b333ee) | `app/emount-bench.html` au commit 99809eb, `connect()` |
| `[app] prêt : <id> — focus par « <module> »` | l'identité de l'objectif et le module de mise au point, tous deux tirés de la réponse `t` de la carte (pages d'avant le commit 5b333ee, qui écrivent toujours le module). firmware2 ne rapporte aucun module : `module=-` (`firmware2/components/host/host.c` au commit c9b674e) | `app/emount-bench.html` au commit c9b674e, `refreshAll()` |
| `[app] prêt : <nom>` | le nom de l'objectif, tiré de la réponse `i` de la carte (pages à partir du commit 5b333ee). Ces pages lisent le module dans la réponse `n` et n'ajoutent ` — focus par « <module> »` que quand `n` en nomme un ; le firmware 1.0 répond à `n` par `er nocap`, donc la ligne s'arrête au nom (le commit b49070f abandonne plus tard le module tout à fait) | `app/emount-bench.html` au commit 99809eb, `refreshAll()` ; `firmware/components/host/host.c` au commit 99809eb, le cas `n` |
| `[app] objectif disparu` | la carte a répondu `nc` (pas d'objectif) à une scrutation de position | `app/emount-bench.html` au commit c9b674e, `pollFast()` |
| `[app] bornes inconnues à cette focale (<f>) : Calibrer pour les mesurer` | la réponse `t` de la carte a cessé de donner des limites de mise au point ; `(?)` quand elle ne donne pas non plus de focale | `app/emount-bench.html` au commit c9b674e, `pollSlow()` |
| `[app] ouverture refusée : <réponse>` | une commande d'ouverture (`a<f>`) a reçu une réponse autre que `ok` | `app/emount-bench.html` au commit c9b674e, `irisGoto()` |
| `[app] déplacement refusé : <réponse>` | une commande de mise au point (`f<n>`) a reçu une réponse autre que `ok` ; `null` signifie aucune réponse du tout (la liaison avait disparu) | `app/emount-bench.html` au commit c9b674e, `focusGoto()` et `send()` |
| `[app] dernière opération : <op>:<résultat>` | le champ `last_op` de la réponse `t` de la carte a changé | `app/emount-bench.html` au commit c9b674e, `pollSlow()` |
| `[app] lecture : <message>` | la lecture du port série USB a échoué ; `<message>` est le texte d'erreur du navigateur, qu'aucun fichier de ce dépôt n'écrit (observé : `The device has been lost.`, `sony.txt` ligne 1419) | `app/emount-bench.html` au commit c9b674e, `readLoop()` |
| `[app] liaison perdue` | la page a perdu la liaison et se déconnecte | `app/emount-bench.html` au commit c9b674e, `readLoop()` |

Le **nom d'export** est `emount-bench-<date et heure>.txt`, la date et l'heure étant l'instant
de l'export en UTC, ses `:` et `.` remplacés par `-` (`app/emount-bench.html` au commit c9b674e, le
gestionnaire `btnExport`, `toISOString()`). Les deux captures nommées ainsi portent donc leur
date d'export.

Toutes les pages, du premier commit du dépôt (75461fa) au commit qui précède 5b333ee, écrivent
ces formes avec le même code ; les captures v1 sont prouvées sur la page au commit 7631eb6
(`app/emount-bench.html` au commit 7631eb6), les captures firmware2 sur la page à leur commit
de preuve, et `samyang.txt` sur la page au commit 99809eb, qui garde toutes les formes du tableau
sauf les deux qui changent à partir du commit 5b333ee (`carte : firmware`, `prêt : <nom>`).

### 2.2 Lignes de la carte communes aux deux lignées de firmware

| Forme | Sens | Preuve (v1 ; firmware2) |
|---|---|---|
| `* tx <t> F0 …` | une trame que la carte a envoyée à l'objectif, en hexadécimal : `F0`, la longueur (2 octets, petit-boutiste, trame entière), la classe, le numéro de séquence, puis les messages, la somme de contrôle (2 octets), `55` (`protocol.md` § 3.1). firmware2 l'écrit entière, découpée comme une trame reçue au-delà de 64 octets ; v1 écrit ses 64 premiers octets, puis ` ...` | `firmware/components/link/link.c` au commit 7631eb6 ; `firmware2/components/journal/journal.c` au commit c9b674e, `frame()` |
| `* rx <t> F0 …` | une trame reçue de l'objectif, même disposition | mêmes fichiers |
| `* rx <t> +<off>/<len>#<id> <hex>` | une trame de plus de 64 octets, découpée en lignes de 64 octets : `<off>` est l'octet de la trame où la ligne commence, `<len>` la longueur de la trame, `<id>` un compteur de trames partagé par les lignes d'une même trame. Joindre les lignes du même `#<id>` dans l'ordre des `<off>` pour obtenir la trame | `firmware/components/link/link.c` au commit 7631eb6 (`<id>` : trames reçues) ; `firmware2/components/journal/journal.c` au commit c9b674e, `hex_lines()` (`<id>` : trames que le journal a traitées) |
| `ok log=<0/1> all=<0/1>` | réponse à `LOG ON`, `LOG ALL`, `LOG OFF` | `firmware/components/diag/diag.c` au commit 7631eb6, `cmd_log()` ; `firmware2/components/host/host.c` au commit c9b674e |
| `ok` | une commande acceptée | `firmware/components/pinefeat/host_pinefeat.c` au commit 7631eb6 ; `firmware2/components/host/host.c` au commit c9b674e |

Les lignes firmware2 valent à chaque commit de preuve firmware2, comme l'énonce la tête du § 3.2.

**`LOG ON` et `LOG ALL`.** Sous `LOG ON`, les trames périodiques ne sont pas écrites ; sous
`LOG ALL`, elles le sont. v1 compte comme périodiques les `0x02`, `0x05` et `0x06` reçus, et écrit la
paire `0x03`/`0x04` de la boucle sous `LOG ALL` seulement (`firmware/components/link/link.c` au commit
7631eb6). firmware2 compte les `0x02` et `0x05` reçus, un `0x06` de 40 octets ou moins, le `0x03`
envoyé et un `0x04` de 14 octets ou moins : un `0x04` qui porte un ordre de mise au point et un `0x06` qui porte un
acquittement sont écrits même sous `LOG ON` (`firmware2/components/journal/journal.c` au
commit c9b674e, `periodic_rx()`, `periodic_tx()`).

**Le plafond de lignes.** v1 écrit au plus 30 lignes de trames reçues par fenêtre d'une seconde
(`firmware/components/link/link.c` au commit 7631eb6, `LOG_RX_PER_S`) ; firmware2 au plus 30
lignes de toute nature (`firmware2/components/journal/journal.c` au commit c9b674e, `PER_S`, `admit()`).
Chacun résume ce qu'il a laissé de côté (§ 3.1, § 3.2) : une capture sous `LOG ALL` est un échantillon, pas le
flux entier. Les trous se voient comme des sauts dans le compteur de trames `#<id>` et dans les numéros de séquence.

### 2.3 Lignes qu'aucun fichier de ce dépôt ne définit

- `ESP-ROM:esp32s3-20210327` (`sony-2.txt` ligne 1) : une ligne que la carte a envoyée pendant que la page attendait
  la réponse à `v`. Aucun fichier de ce dépôt ne l'écrit ; la page la montre comme une réponse
  inattendue (§ 2.1).
- Le texte qui suit `[app] lecture :` (§ 2.1).
- Ce que l'objectif met dans ses trames : les documents le décrivent (`protocol.md` § 7) ; les captures
  ne font que le consigner.

## 3. Lignes de la carte, par lignée de firmware

### 3.1 v1 (commit de preuve 7631eb6)

| Forme | Sens | Preuve |
|---|---|---|
| `* rxflood suppressed=<n> in_last_window rx_frames=<total> (DUMP <type> pour voir une trame)` | `<n>` trames reçues laissées de côté par le plafond dans la dernière fenêtre ; `<total>` : trames reçues depuis le démarrage. Dans v1, seules les trames reçues comptent pour le plafond | `firmware/components/link/link.c` au commit 7631eb6, `link_log_budget()` |
| `* boot lens=0 why=<cmd>` | un redémarrage de l'objectif demandé (`b`) | `firmware/components/control/control.c` au commit 7631eb6 |
| `* boot step=power logic=<0/1> motor=<0/1>` | les deux rails de l'objectif | `firmware/components/control/lensctl.c` au commit 7631eb6 |
| `* boot step=init done=<0/1> loop=1 rx05=<n>` | l'initialisation est terminée, la boucle tourne ; `<n>` : les `0x05` reçus | même fichier |
| `* boot step=home result=deja_fait (0x10 de l'init)`, `* boot step=calibrate result=stored source=<src>` | pas de second retour à l'origine (le `0x10` de l'init l'a fait) ; limites tirées du stockage | même fichier |
| `* boot driver=<nom> caps=<liste>`, `* boot caps=<liste> driver=<nom>`, `* boot identity="<id>" version=<v>` | le driver choisi pour l'objectif, ses capacités, l'identité qu'il a construite | même fichier |
| `* boot result=ok attempts=<n>` | le boot a réussi, après `<n>` tentatives | `firmware/components/control/control.c` au commit 7631eb6 |
| `* lens present=<0/1>` | objectif absent / présent | `firmware/components/control/lensctl.c` au commit 7631eb6 |
| `* std step=handshake result=<r> …` | la poignée de main de la mise sous tension (`protocol.md` § 2) : `ok lens_cs_up_us=<µs>`, plus `hint=LENS_CS_deja_haut_objectif_deja_reveille` sous 200 µs ; ou `<échec> hint=on_tente_le_0x01_quand_meme` | `firmware/components/session/std.c` au commit 7631eb6 |
| `* std step=01 reply_len=<n>`, `step=07 reply_len=<n>`, `step=08 body_flags=<hh> reply_len=<n>`, `step=0B/09/0D ok`, `step=10 homing=done`, `step=0A ok` | chaque requête de l'initialisation a reçu sa réponse ; `<n>` : la taille du message de la réponse | même fichier |
| `* std step=3F rx02=<n> reply=<hex>` | la réponse `0x3F` (le nom), brute, octet de type compris ; `<n>` : les `0x02` reçus pendant l'attente | même fichier |
| `* homing done t=<ms>` | la réponse différée au `0x10` est arrivée | même fichier |
| `* lens mf=<0/1> 0x05[62]=<hh>`, `* lens btn=<hh>` | l'offset 62 et l'offset 64 du `0x05` ont changé | même fichier |
| `* lens fnum_x10=<f×10> …`, `* lens std_move=<n>`, `* lens pos=<n>` | l'ouverture (nombre f × 10) lue dans le `0x05` ; l'offset 60 du `0x05` comme nombre signé ; la position de mise au point du `0x06`. Au plus une ligne par 100 ms, sur changement | même fichier |
| `* ring ap fnum_x10=<f×10> source=board` | la cible d'ouverture que la carte a fixée, à un tiers de diaphragme de la précédente, après un tour de bague | même fichier, `std_ap_step()` |
| `* limits focal=<mm> source=<src> min=<n> max=<n> home=<n>` | limites de mise au point stockées pour cette focale | `firmware/components/calib/calib.c` au commit 7631eb6 |
| `* svc main=<c> …` | une réponse sur le canal de service `0x40` (`samyang.md` § 6) : `V` donne la version du firmware de l'objectif | `firmware/components/drv_samyang/drv_samyang.c` au commit 7631eb6 |
| `* lens switch_notify=ok astro=? hint=…` | les notifications du canal de service ont été armées | même fichier |
| `* ring mode=<aperture/focus> source=<s> 0x05[62]=<hh>` | le rôle de la bague, d'après l'offset 62 du `0x05` | même fichier |
| `* ring gesture pulses=<n> (seuil <s> par tiers de diaph.)` | la fin d'un geste de bague (une pause de 400 ms) : `<n>` le nombre de `0x05` dont l'offset 60 est non nul, signé selon le sens ; `<s>` le nombre de telles trames par tiers de diaphragme | même fichier |

### 3.2 firmware2 (commits de preuve c9b674e, 5549081, 75a30de, 4cf8726)

Dans firmware2, chaque ligne du journal porte le temps de la carte `<t>` après son mot-clé, et le plafond
compte toutes les lignes, pas seulement les trames reçues : sous un `LOG ON` ou un `LOG ALL` chargé, des lignes d'événement peuvent
aussi être laissées de côté.

Chaque ligne du tableau est prouvée au premier commit de preuve où sa forme apparaît, et le même code
l'écrit encore à chaque commit de preuve ultérieur : `firmware2/components/journal/journal.c` au commit 5549081,
au commit 75a30de et au commit 4cf8726 écrit chaque forme de journal de ce tableau et du § 2.2
qu'un commit de preuve antérieur écrivait, et `firmware2/components/host/host.c` au commit 5549081, au
commit 75a30de et au commit 4cf8726 chaque réponse des deux tableaux. Les lignes marquées c9b674e
valent donc aussi pour `195_sony.txt` (5549081), `sony-2.txt` et `firmware2_ring.txt` (75a30de),
et `sony.txt` (4cf8726).

| Forme | Sens | Preuve |
|---|---|---|
| `* rxflood <n>` | `<n>` trames reçues laissées de côté par le plafond dans la dernière fenêtre | `firmware2/components/journal/journal.c` au commit c9b674e, `admit()` |
| `* session <t> <état>` | la machine d'états de la session est entrée dans `<état>` : `off`, `powering`, `identifying`, `homing`, `restoring`, `ready`, `recovering`, `fault` (puis l'erreur) | même fichier, `bsk_journal_session()`, `bsk_state_name()` |
| `* std <t> step=handshake result=<r>[ lens_cs_up_us=<µs>]` | la poignée de main de la mise sous tension : `ok`, `LENS_CS_never_high` (alors sans temps), `LENS_CS_stuck_high` ; `<µs>` : le temps que `LENS_CS` a mis à monter, `0` quand il était déjà haut | même fichier, `bsk_journal_handshake()` |
| `* motion <t> <état>` | la machine des déplacements de mise au point est entrée dans `<état>` : `idle`, `planning`, `commanded`, `moving`, `settling`, `arrived`, `stalled`, `aborted` | même fichier, `bsk_journal_motion()`, `bsk_motion_name()` |
| `er nocap`, `er nocap aperture`, `er busy`, `er range nomark` | refus : non servi (`aperture` : aucune plage d'ouverture connue) ; un déplacement en cours ; aucune marque stockée | `firmware2/components/host/host.c` au commit c9b674e |
| `* lens <t> 0x05[<off>]=<hh>` | l'offset 62, 64 ou 66 du `0x05` a changé ; la première valeur de chacun dans une session est écrite aussi | `firmware2/components/journal/journal.c` au commit 75a30de, `bsk_journal_lens()` ; `firmware2/components/session/ring.c` au commit 75a30de, `ring_frame()` |
| `* ring <t> mode=<aperture/focus> source=0x05` | le rôle de la bague, d'après l'offset 62 du `0x05` (`01` ouverture, `03` mise au point) | `firmware2/components/journal/journal.c` au commit 75a30de |
| `* restore <t> mark=<n> dir=<inc/dec> x=<n> path=direct`, `* restore <t> end=<raison>` | le retour à la marque stockée à la fin d'un démarrage | même fichier |
| `* std <t> step=08 body_flags=<hh> samyang=<yes/no>` | la requête `0x08` de l'init est envoyée : son offset 0, et si l'objectif a été reconnu comme un Samyang | même fichier |
| `* ring <t> gesture pulses=<n> thirds=<m>` | la fin d'un geste de bague dans le rôle d'ouverture (une pause de 400 ms, ou un changement de sens) : `<n>` le nombre de `0x05` dont l'offset 60 est non nul, signé selon le sens, `<m>` les tiers de diaphragme appliqués | même fichier ; `firmware2/components/session/ring.c` au commit 75a30de, `gesture_end()` |
| `* ring <t> gesture pulses=<n> thirds=<m> frames=<k> capped=<c>` | la même, mais `<n>` est désormais la **somme** signée de l'offset 60 des `0x05` sur le geste (commit a252911), `<k>` le nombre de `0x05` dont l'offset 60 est non nul, `<c>` les tiers écartés par la limite de trois par seconde | `firmware2/components/journal/journal.c` au commit 4cf8726 ; `firmware2/components/session/ring.c` au commit 4cf8726 |
| `* <tx/rx> <t> ~<tt>[ s<hh>][ <off>=<hex>…]` | **forme différentielle**, sous `LOG ALL` seulement : la trame de type `<tt>` écrite comme ses changements par rapport à la trame précédente de même sens et de même type (`0x03`, `0x04` envoyés ; `0x02`, `0x05`, `0x06` reçus). `s<hh>` : le numéro de séquence, écrit seulement quand il ne suit pas le pas précédent. `<off>=<hex>` : à partir de l'offset de message `<off>` (`protocol.md` § 0), les octets changés, mis bout à bout. Rien après `~<tt>` : la trame est identique. La première trame de chaque sorte est écrite entière, et les références sont abandonnées après un `0x0A` et après toute ligne laissée de côté | même fichier, `diff_line()`, `frame_all()` |

Sous `LOG ALL`, la forme différentielle (à partir du commit c9ae37f) sort aussi les trames du
plafond ; avant elle, `LOG ALL` écrit des trames entières sous le plafond, avec des lignes `* rxflood`.

### 3.3 firmware, version 1.0 (commit de preuve 99809eb)

`samyang.txt` utilise les formes du § 3.2 (`firmware/components/journal/journal.c` au commit 99809eb)
et deux de plus :

| Forme | Sens | Preuve |
|---|---|---|
| `* btn <t> press=<short/long/held> result=<ok/er/ignore>` | le bouton du fût, décidé au relâchement | `firmware/components/journal/journal.c` au commit 99809eb, `bsk_journal_btn()` |
| `* mark <t> set key=<clé> pos=<n> dir=<inc/dec>` | une marque stockée pour cet objectif : sa clé de stockage, sa position et son sens d'approche | même fichier, `bsk_journal_mark()` |

## 4. Les captures, une par une

### 4.1 `emount-bench-2026-09-28T17-45-01-034Z.txt`

- **Firmware de la carte : v1, à partir du commit e099498.** Les formes de journal v1 (§ 3.1), dont
  `* std step=3F …` (ligne 25), écrite pour la première fois au commit e099498. Le code v1 ne change pas après
  le commit c96d3e2 : la capture ne peut pas distinguer les commits de e099498 à c96d3e2.
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 2) ; `* boot identity="Sony FE 24-105mm F4 G OSS fw3.01"`
  (ligne 51).
- **Page** : `carte : protocole 1.3` (ligne 1), `focus par « standard »` (ligne 2) : une page d'avant le
  commit 5b333ee.
- **Date** : 2026-09-28, exportée à 17:45:01 UTC (nom de fichier, § 2.1) ; l'horloge de la page indique
  19:44:26–19:44:56, heure locale en avance de deux heures sur UTC.
- **Ce qu'elle montre** : `LOG ON` (ligne 3), un redémarrage de l'objectif `b` (ligne 5) et le boot v1 complet : poignée de main
  avec l'objectif déjà réveillé (ligne 15), les requêtes et réponses de l'init, le nom compris
  (lignes 15-48), les limites stockées (ligne 53), le boot réussi (ligne 57). `LOG ALL` (ligne 62) : la boucle sous le
  plafond, avec les messages `0x02` de classe 2 du Sony (lignes 64, 67), des trames `0x03` de 32 octets qui
  finissent par un message `2F` ajouté (ligne 69), et des lignes `* rxflood suppressed=…` (à partir de la ligne 222).
  `LOG OFF` à la ligne 950.
- **Citée par** : `protocol.md` § 3.2, § 3.3, § 4.2, § 7.2.

### 4.2 `firmware1_ring.txt`

- **Firmware de la carte : v1, à partir du commit 75461fa, avant 9f90b7d.** La ligne
  `* lens switch_notify=ok astro=? hint=decide_a_la_premiere_bascule_M1_ou_au_premier_appui`
  (ligne 63) est écrite par le code v1 jusqu'au commit 7631eb6 ; le commit 9f90b7d l'a retirée. Toutes les autres formes
  de la capture sont déjà écrites au commit 75461fa, le premier état du dépôt.
- **Objectif** : `Samyang AF 135.0mm f/1.8-22 fw1.05` (ligne 2) ; `* svc main=V version=1.05` (ligne 51).
- **Page** : d'avant le commit 5b333ee (`carte : protocole 1.3`, ligne 1).
- **Date** : non consignée. Horloge de la page : 05:54:36–05:55:02. Commits de la fenêtre : du 2026-09-20 au 2026-09-25.
- **Ce qu'elle montre** : un redémarrage `b` (ligne 5) avec `LENS_CS` jamais haut (ligne 13), l'init
  `0x01`, `0x07`, `0x08`, `0x0B`/`0x09`/`0x0D`, `0x10`, `0x0A` (lignes 14-46), le canal de service
  (réponse `'V'` ligne 51, `'M'` envoyé ligne 58, sa réponse ligne 62), le boot réussi (ligne 65). Puis la bague d'ouverture tournée :
  des lignes `* lens std_move`, `* ring ap`, `* lens fnum_x10` et `* ring gesture` (lignes 67-160).
- **Citée par** : `samyang.md` § 3.2.

### 4.3 `emount-bench-2026-09-29T18-12-13-937Z.txt`

- **Firmware de la carte : firmware2, à partir du commit c9b674e, avant 5549081.** La
  ligne de poignée de main (ligne 85) est écrite à partir du commit c9b674e. `c` reçoit la réponse `ok`, suivie de
  `* session … homing` (lignes 111-113) : le commit 5549081 a cessé de servir `c`. `f65535` reçoit la réponse `ok`
  (lignes 578-579) : le commit 20671f9, plus tardif encore, refuse une cible hors des limites.
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 2).
- **Page** : d'avant le commit 5b333ee (ligne 1).
- **Date** : 2026-09-29, exportée à 18:12:13 UTC (nom de fichier) ; horloge de la page 20:08:24–20:11:46,
  heure locale en avance de deux heures sur UTC.
- **Ce qu'elle montre** : des déplacements de mise au point sans le journal (lignes 3-78), l'ouverture refusée
  (`er nocap aperture`, lignes 31-36), `er busy` (ligne 51), `ms` et `mg` refusés (lignes 73-78) ;
  `LOG ON` (ligne 79), redémarrage (ligne 81), ready (ligne 109) ; `c`, un retour à l'origine avec `10 08` (lignes 111-120) ;
  `LOG ALL` (ligne 121) : la boucle avec des lignes `* rxflood`, un déplacement vers `f0` (ligne 393), vers `f65535`
  (ligne 578), `c` (ligne 700) ; la liaison perdue (lignes 1543-1548).
- **Citée par** : `protocol.md` § 3.3, § 4.2, § 7.4.1, § 7.4.2, § 7.5, § 7.6, § 7.6.1, § 7.8,
  § 7.14, § 11.

### 4.4 `sony_boutons.txt`

- **Firmware de la carte : firmware2, à partir du commit d01ebf0, avant 5f13a3e.** La
  forme `* rxflood <n>` est celle de firmware2 (§ 3.2) et la page a reçu sa réponse à `v`, que firmware2
  sert à partir du commit d01ebf0. Sous `LOG ALL`, les trames sont entières et plafonnées (lignes 51-111),
  ce qui écarte le commit c9ae37f et les suivants (§ 3.2). L'offset 3 du `0x04` vaut `81` tandis que l'offset 62
  du `0x05` vaut `01` (lignes 52-54) : à partir du commit 5f13a3e, la carte met à 1 le bit 1 de cet octet quand la
  bague a le rôle d'ouverture (`firmware2/components/session/ring.c` au commit 5f13a3e,
  `BODY_AF_BIT`), comme le montre `sony.txt` ligne 53.
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 2).
- **Page** : d'avant le commit 5b333ee (ligne 1).
- **Date** : non consignée. Horloge de la page : 23:45:07–23:46:13. Commits de la fenêtre : du 2026-09-27 au 2026-09-30.
- **Ce qu'elle montre** : 23 déplacements absolus de mise au point sans le journal (lignes 3-48) ; `LOG ALL`
  (ligne 49) : la boucle, pendant que les offsets 62, 64 et 66 du `0x05` changent (lignes 53, 113, 293, 652, 772) ;
  `LOG OFF` à la ligne 831.
- **Citée par** : `protocol.md` § 7.5.

### 4.5 `195_samyang.txt`

- **Firmware de la carte : firmware2, à partir du commit d01ebf0, avant 5f13a3e**, sur les mêmes
  preuves que `sony_boutons.txt` : `* rxflood <n>` (ligne 1), des trames entières sous `LOG ALL`, l'offset 3
  du `0x04` à `81` tandis que l'offset 62 du `0x05` vaut `01` (lignes 3-5).
- **Objectif** : la capture ne le nomme pas. `samyang.md` (§ 4.3, § 4.8, § 5.1, § 5.4) l'attribue
  au Samyang AF 135.
- **Page** : la capture ne la montre pas (elle commence après la connexion).
- **Date** : non consignée. Horloge de la page : 23:02:11–23:02:56. Commits de la fenêtre : du 2026-09-27 au 2026-09-30.
- **Ce qu'elle montre** : la boucle sous `LOG ALL`, prise en son milieu (pas d'en-tête) : `0x03`, `0x04`, `0x05`
  (105 octets, deux lignes), `0x06`, et des lignes `* rxflood`. L'offset 60 du `0x05` et la position du `0x06`
  bougent ensemble (lignes 124-146) ; l'offset 64 passe à `08` (ligne 865) et revient ; l'offset 62
  passe à `03` (ligne 395) et revient. `LOG OFF` à la ligne 1291, puis la liaison est perdue.
- **Citée par** : `samyang.md` § 4.3, § 4.8, § 5.1, § 5.4.

### 4.6 `195_sony_boutons.txt`

- **Firmware de la carte : firmware2, à partir du commit c9b674e, avant 5f13a3e.** La
  ligne de poignée de main (ligne 8) est écrite à partir du commit c9b674e ; des trames entières plafonnées sous `LOG ALL` et
  l'offset 3 du `0x04` à `81` avec l'offset 62 du `0x05` à `01` (lignes 37-39), comme au § 4.4.
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 2).
- **Page** : d'avant le commit 5b333ee (ligne 1).
- **Date** : non consignée. Horloge de la page : 23:04:25–23:04:43. Commits de la fenêtre : du 2026-09-29 au 2026-09-30.
- **Ce qu'elle montre** : `LOG ON`, redémarrage `b`, poignée de main avec `lens_cs_up_us=0` (ligne 8), l'init,
  ready (ligne 33) ; `LOG ALL` (ligne 34) : la boucle, avec des lignes `* rxflood` ; `LOG OFF` à la ligne 306.
- **Citée par** : `protocol.md` § 7.5.

### 4.7 `195_sony.txt`

- **Firmware de la carte : firmware2, à partir du commit 5549081, avant 2baff88.** `h` et
  `c` reçoivent la réponse `er nocap` (lignes 253-256) : à partir du commit 5549081, ils ne sont pas servis (`firmware2/components/host/host.c`
  au commit 5549081, la réponse à une ligne inconnue). `a22` reçoit la réponse `er nocap aperture` alors que la
  session est ready (lignes 118-119) : à partir du commit 2baff88, la carte lit la plage d'ouverture dans la
  réponse au `0x08` et sert `a`. Aucune ligne `* lens` à aucun des six démarrages, et l'offset 3 du `0x04` vaut
  `81` (ligne 36) : cohérent, puisque le commit 5f13a3e vient après 2baff88.
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 2).
- **Page** : d'avant le commit 5b333ee (ligne 1).
- **Date** : non consignée. Horloge de la page : 22:57:33–23:00:09. Commits de la fenêtre : du 2026-09-29 au 2026-09-30.
- **Ce qu'elle montre** : `LOG ON`, un redémarrage (ligne 5), la poignée de main (ligne 8), l'init (lignes 10-31),
  ready (ligne 32) ; une série de déplacements de mise au point absolus et relatifs, chacun avec son `0x04` qui porte un
  ordre `1D` et le `0x06` suivi de `1D 00` (à partir de la ligne 33), un `stalled` (ligne 45) ; l'ouverture
  refusée (lignes 118-126, 247-252) ; `h` et `c` refusés ; cinq redémarrages de plus (lignes 257-440), dont un
  avec `lens_cs_up_us=0` (ligne 378) ; la liaison perdue (lignes 457-458).
- **Citée par** : `protocol.md` § 1.4, § 2, § 4.2, § 6.2, § 7.4.2, § 7.6, § 7.6.1, § 11.

### 4.8 `sony-2.txt`

- **Firmware de la carte : firmware2, à partir du commit 5f13a3e, avant c9ae37f.** Les lignes `* lens`
  et `* ring … source=0x05` (lignes 6-9) sont écrites à partir du commit 5f13a3e, et l'offset 3 du `0x04`
  vaut `83` pendant que la bague a le rôle d'ouverture (ligne 13). Sous `LOG ALL`, les trames sont
  entières et plafonnées, avec des lignes `* rxflood` (à partir de la ligne 42) : avant le commit c9ae37f.
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 3).
- **Page** : d'avant le commit 5b333ee (ligne 2).
- **Date** : non consignée. Horloge de la page : 04:31:09–04:31:28. Commits de la fenêtre : du 2026-09-30 au 2026-10-02.
- **Ce qu'elle montre** : une ligne inattendue en réponse à `v` (ligne 1, § 2.3) ; `LOG ON` (ligne 4) ; le
  rôle de la bague basculé sur la mise au point puis rétabli (lignes 6-9) ; `LOG ALL` (ligne 10) : la boucle d'une session
  déjà en cours (aucune init dans le fichier), des trames entières, des lignes `* rxflood` ; `LOG OFF` à la ligne 252.
- **Citée par** : `protocol.md` § 4.2, § 7.5, § 7.6.

### 4.9 `firmware2_ring.txt`

- **Firmware de la carte : firmware2, à partir du commit 75a30de, avant a252911.** La ligne
  `* std … step=08 … samyang=yes` (ligne 19) est écrite à partir du commit 75a30de ; les lignes de geste portent
  `thirds=` et pas de `frames=` (à partir de la ligne 51), la forme écrite à partir du commit e484995 et avant
  a252911.
- **Objectif** : `SAMYANG AF 135mm F1.8` (ligne 2), le nom de sa réponse au `0x3F` (lignes 17-18).
- **Page** : d'avant le commit 5b333ee (ligne 1).
- **Date** : non consignée. Horloge de la page : 05:47:06–05:49:00. Commits de la fenêtre : 2026-10-02.
- **Ce qu'elle montre** : `LOG ON`, redémarrage (ligne 5), `LENS_CS` jamais haut (ligne 10), l'init avec le
  nom du `0x3F` (lignes 12-38), le retour à la marque stockée : `restoring`, un ordre `1D` vers 24384 et
  son acquittement `1D 00`, `ready` (lignes 39-48) ; puis la bague tournée dans le rôle d'ouverture :
  37 lignes de geste (lignes 51-87).
- **Citée par** : `samyang.md` § 1.1, § 1.3, § 4.2, § 4.4.

### 4.10 `sony.txt`

- **Firmware de la carte : firmware2, à partir du commit 4cf8726, avant 5b333ee.** La
  forme différentielle `~<tt>` sous `LOG ALL` (à partir de la ligne 54) est écrite à partir du commit c9ae37f, les
  lignes de geste avec `capped=` (ligne 38) à partir du commit 4cf8726. La page lit `v` comme
  `protocole 1.3` (ligne 1) : à partir du commit 5b333ee, la carte répond à la place la version de son firmware,
  `1.0b` (`firmware/components/host/host.c` au commit 5b333ee ; `firmware/CMakeLists.txt` au commit
  5b333ee, `PROJECT_VER`).
- **Objectif** : `FE 24-105mm F4 G OSS` (ligne 2).
- **Page** : d'avant le commit 5b333ee.
- **Date** : non consignée. Horloge de la page : 14:47:53–14:48:40. Commits de la fenêtre : 2026-10-02.
- **Ce qu'elle montre** : `LOG ON`, redémarrage (ligne 5), poignée de main (ligne 8), l'init complète : `0x01`, `0x07`,
  `0x3F`, `0x08`, `0x0B`, `0x09`, `0x0D`, `0x10` (réponse différée, lignes 29-30), `0x0A` (lignes
  10-32) ; des lignes `* lens` et `* ring`, ready (ligne 37) ; des gestes de bague ; `LOG ALL` (ligne 47) : la boucle
  en forme différentielle ; `LOG OFF` à la ligne 1418, puis la liaison est perdue.
- **Citée par** : `protocol.md` § 2, § 3.3, § 3.4, § 4.2, § 6.1, § 7.1, § 7.7, § 7.8, § 7.9, § 7.10,
  § 7.11, § 7.13, § 7.14, § 7.19, § 11.

### 4.11 `samyang.txt`

- **Firmware de la carte : firmware version 1.0, à partir du commit 99809eb.** La carte répond à `v` par `1.0`
  (ligne 1) : `PROJECT_VER` vaut `1.0` à partir du commit 99809eb (`firmware/CMakeLists.txt` au commit
  99809eb) ; avant lui, `1.0b` (commit 5b333ee). Toutes les formes de la capture sont déjà écrites à
  99809eb, la commande de marque `js` comprise (§ 3.3). La ligne de page `prêt : <nom>`, sans
  `focus par` (ligne 2), est ce que toute page à partir du commit 5b333ee écrit pour une carte qui répond à `n`
  par `er nocap`, comme le fait ce firmware (§ 2.1) : elle ne resserre pas la fenêtre. Toutes les
  formes de la capture sont encore écrites au commit 111fda2 (`4_Firmware/components/journal/journal.c`
  et `5_App/emount-bench.html` au commit 111fda2), et `PROJECT_VER` vaut encore `1.0` : la capture
  ne peut pas être placée plus précisément.
- **Objectif** : `SAMYANG AF 135mm F1.8` (ligne 2).
- **Page** : à partir du commit 5b333ee (`carte : firmware`, ligne 1).
- **Date** : non consignée. Horloge de la page : 00:19:21–00:21:55.
- **Ce qu'elle montre** : `LOG ON` (ligne 3) ; des gestes de bague (lignes 5-32 et plus loin) ; trois déplacements
  (`f15359` ligne 33, `f25726` ligne 44, `f26995` ligne 73), chacun avec son `0x04` qui porte un ordre `1D`
  et le `0x06` suivi de `1D 00` ; une marque stockée avec `js` (lignes 41-43) ; deux fois, le bouton du fût
  pressé (`0x05[64]=08` puis `00`, lignes 52-53 et 81-82) et un appui court qui renvoie
  l'objectif à la marque (lignes 55, 84).
- **Citée par** : `samyang.md` § 0, § 4.2, § 4.3, § 4.4, § 4.8, § 5.1.

## 5. Les captures de `4_Firmware/traces/`

Quatre captures du Samyang AF 135 F1.8 FE, firmware 1.05, publiées avec les tests du firmware,
qui les lisent (`4_Firmware/sim/test/replay.c`, `4_Firmware/sim/test/test_session135.c`,
`4_Firmware/sim/test/test_lens135.c`, `5_App/test/test_app_vm.cjs`). Leurs noms de fichier portent
2026-09-20. Elles ont été prises avec un firmware de carte v1 plus ancien que le premier commit de ce
dépôt : `4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 1 nomme la version de carte
`0.8.10`, là où `firmware/CMakeLists.txt` au commit 75461fa fixe `0.9.3`, et
`4_Firmware/traces/sy135-2026-09-20-reboots-0x10-stall.txt` ligne 136 a une ligne `* boot module=…`
qu'aucun commit du dépôt n'écrit. La plupart de leurs lignes de journal ont les formes v1 du
§ 3.1 ; le § 3.1 ne couvre pas les plus anciennes (`* boot module=…`, `* lens astro=…`,
`* btn court=…`).

- `4_Firmware/traces/sy135-2026-09-20-full.txt` (395 lignes) : un redémarrage `b` et le boot v1 complet
  (lignes 1-59), `DUMP 05` et `DUMP 06` (lignes 61-64), une seconde de `LOG ALL` (lignes 65-194), puis
  `LOG ON` (ligne 199) et la bague tournée dans le rôle d'ouverture, jusqu'à `q` (ligne 389).
- `4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` (425 lignes) : `LOG ON`, des appuis sur le bouton
  (court, ligne 26 ; long, ligne 88), deux redémarrages (lignes 116 et 215), et le mode astro de l'objectif
  détecté après le second (ligne 300).
- `4_Firmware/traces/sy135-2026-09-20-reboots-0x10-stall.txt` (951 lignes) : quatre redémarrages `b`
  (lignes 102, 233, 474, 828) et deux autres pertes de l'objectif (lignes 310 et 535), chacune suivie d'un nouveau
  boot ; le boot de la ligne 548 nomme l'objectif `Samyang AF fw1.05` et sa calibration échoue
  (lignes 553 et 575).
- `4_Firmware/traces/sy135-2026-09-20-dump05.txt` (11 lignes) : pas un export de la page, une liste
  annotée de trames `0x05` brutes de 97 octets, avec le sélecteur de mode en position M2, M1, puis de nouveau M2,
  et un `0x06` au repos ; ses lignes `#` sont les commentaires de la personne qui l'a faite.

`protocol.md` et `samyang.md` les citent sous la forme `` `4_Firmware/traces/<file>` line <n> ``.
