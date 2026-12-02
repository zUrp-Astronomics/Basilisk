# Objectifs Samyang en monture E — ce que voit le boîtier

[English](samyang.md)

## 0. Ce qu'est ce document

C'est le supplément Samyang au [protocole commun](protocol.fr.md). Il couvre l'identité des modèles, la session de l'AF 135, le mouvement, les commandes et le sous-ensemble de service borné qu'utilise Basilisk. Les offsets commencent après le type du message ; les tailles l'incluent. Les champs de plusieurs octets sont en little-endian, sauf mention contraire.

Les preuves directes au banc concernent **l'AF 135 en firmware 1.05**. L'analyse statique concerne **le 1.06** et onze autres images listées au § 1. Un désaccord entre ces versions reste un désaccord ; une capture est une preuve pour l'appareil qui l'a produite. Les références au code établissent le comportement de la carte ou du simulateur, pas une mesure indépendante de l'objectif.

Les paragraphes ou tableaux marqués **analyse statique, non observé** gardent ce statut dans toute la section. Les captures sont citées par leur nom de fichier d'origine et leur ligne. Voir la [provenance](provenance.fr.md) pour la matrice des sources et la limite de publication. Les algorithmes de calibration internes, les cartes mémoire et les procédures d'écriture usine sont omis ; les champs d'interface décodés et leurs limites restent.

Les numéros de section sont conservés pour les renvois des commentaires du firmware, notamment le § 6.3 et le § 7.2. Ces sections énoncent désormais le contrat de service public et les conclusions sur les effets persistants plutôt qu'un inventaire des commandes usine.

## 1. Les douze modèles

### 1.1 Identité

Analyse statique, non observé, sauf la ligne de l'AF 135 (captures citées) et la colonne ExifTool.

| Modèle | Firmware lu | Microcontrôleur | LensType2, `0x07` offsets 9-10 | Nom `0x3F` (offsets 1-64) | Nom ExifTool pour ce LensType2 |
|---|---|---|---|---|---|
| AF 135 F1.8 FE | 1.06 (objectif du banc : 1.05) | PIC32 | 8 | `SAMYANG AF 135mm F1.8` | aucun (ExifTool range le 135 sous 51518) |
| V-AF 24 T1.9 | 1.06 | PIC32 | 12 | `SAMYANG VAF 24mm T1.9`, ou `SAMYANG ANA 24mm T1.9` avec un accessoire anamorphique | aucun |
| AF 35-150 F2-2.8 | 7.03 | STM32 | 13 | `SAMYANG AF 35-150mm F2-2.8` | Samyang AF 35-150mm F2-2.8 |
| AF 16 F2.8 | 3.02 | STM32 | 23 | `LK SAMYANG AF 16mm F2.8 P FE` | aucun |
| AF 14 F2.8 (STM32, « 14 A » ci-dessous) | 3.27 | STM32L451 | `0xC931` = 51505 | `SAMYANG AF 14mm F2.8` | Samyang AF 14mm F2.8 or Samyang AF 35mm F2.8 |
| AF 14 F2.8 (PIC32, « 14 P » ci-dessous) | 2.27 | PIC32 | `0xC931` = 51505 | `SAMYANG AF 14mm F2.8` | le même |
| AF 24 F1.8 (deux fichiers, « 24 » et « 24 A ») | 2.05 et 3.05 | PIC32 | `0xC93A` = 51514 | `SAMYANG AF 24mm F1.8` | Samyang AF 24mm F1.8 |
| AF 75 F1.8 | 1.07 | PIC32 | `0xC938` = 51512 | `SAMYANG AF 75mm F1.8` | Samyang AF 75mm F1.8 |
| AF 85 F1.4 II | 1.03 | PIC32 | 9 | `SAMYANG AF 85mm F1.4 II` | aucun |
| AF 35 F1.4 P FE | 1.02 | STM32L451 | 20 | `SAMYANG AF 35mm F1.4 P FE` | Samyang AF 35mm F1.4 P FE |
| AF 14-24 F2.8 | 1.03 | STM32L4 | 21 | `SAMYANG AF 14-24mm F2.8` | Samyang AF 14-24mm F2.8 |

- **L'AF 135, sur le fil** : LensType2 `08 00` = 8 (`4_Firmware/traces/sy135-2026-09-20-full.txt`
  ligne 12) ; le nom `SAMYANG AF 135mm F1.8`, complété par des zéros (`traces/firmware2_ring.txt`
  lignes 17-18) ; la version 1.05, dans le `0x07` et dans la réponse `'V'` du canal de service
  (`4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 12 et 43).
- **La version** est la réponse `'V'` du canal de service (§ 6.3), deux octets, majeur puis mineur.
  L'AF 135 la met aussi au `0x07` offsets 5-6, octet de poids fort en premier (`01 05` = 1.05,
  `protocol.md` § 7.7) ; le 24 aussi (`02 05`), le 24 A (`03 05`) et le 14 A (`03 27`) (analyse
  statique, non observé). Le premier chiffre nomme la génération électronique sur les paires 14 et
  24 : 2.xx pour la carte d'origine, 3.xx pour la nouvelle (analyse statique, non observé).
- **Les noms ExifTool** : `https://exiftool.org`, `Sony.pm`, `%sonyLensTypes2` ; la copie générée dans
  ce dépôt est `4_Firmware/components/host/lens_names.c`, table `T`. Les LensType2 8, 9, 12 et 23 n'y
  sont pas. Le code ExifTool 32823 (« Sony FE 85mm F1.4 GM or Samyang AF 85mm F1.4 ») n'est pas ce
  qu'envoie l'AF 85 II.
- **La famille du microcontrôleur** compte pour le boîtier en un seul endroit : la génération STM32
  du 14 diffère de son jumeau PIC32 et de l'AF 135 par la poignée de main, les réponses du homing, le
  `0x0A` et la veille (§ 8.1).

### 1.2 Reconnaître un Samyang

Analyse statique, non observé, sauf là où une trace ou le code est cité.

- **Les offsets 1-2 du `0x07` n'identifient aucun fabricant.** Les douze envoient `03 70`, et le
  Tamron F051 aussi (`protocol.md` § 7.7). L'AF 135 l'envoie sur le fil
  (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 12).
- **Le nom `0x3F` contient `SAMYANG` sur les douze** ; l'AF 16 le préfixe de `LK `, si bien qu'une
  règle « commence par SAMYANG » le manque. Les six modèles les plus anciens servent le `0x3F` dans
  tout état (§ 2.1) ; sur les six plus récents, le nom ne varie pas avec l'état de l'objectif.
- **Collisions de LensType2.** Le 14 A et le 14 P partagent `0xC931`, et ExifTool donne aussi ce code
  à un AF 35 F2.8 que le projet n'a pas lu. Le 24 et le 24 A partagent LensType2, nom et conception
  interne ; seule la version les sépare. Aucun LensType2 des douze n'est celui du Tamron F051
  (`0xC134`) ni du Sony FE 24-105 G (`0x8025`).
- **La règle de notre carte** (`4_Firmware/components/session/init.c`, `init_recognize()`) : un nom
  qui commence par `SAMYANG ` ou `LK SAMYANG `, ou un LensType2 de la liste fermée 8, 9, 12, 13, 20,
  21, 23, `0xC938`, `0xC93A`. `0xC931` n'est pas dans la liste : les deux AF 14 sont reconnus par leur
  nom seulement. L'AF 135 (LensType2 8) est déclaré à part à `bench_core` (§ 7.4).
- **Un message hors du jeu standard ne part que vers un Samyang reconnu** (`CLAUDE.md` du dépôt ;
  `bench_core.c`, `svc_ok()`) : un Sony FE 24-105 G qui reçoit un `'V'` inonde la ligne de `0x02`
  jusqu'à ce qu'on coupe son alimentation.

### 1.3 Les champs décodés des réponses constantes

Analyse statique, non observé, sauf là où une capture ou le code est cité.

**Réponse `0x01`** (33 octets).

- AF 135, sur le fil : `01 FF 9F 38 5D A2 60 18 5E` suivi de 24 zéros
  (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 9) ; les types qu'elle liste sont dans
  `protocol.md` § 7.1.
- 14 A et 14 P (analyse statique, non observé) : le bitmap des offsets 0-7 liste 01-0D, 10-19, 1B,
  1C, 1D, 1F, 22, 23, 24, 26, 27, 28, 2E, 2F, 34, 35, 3A-40. Offsets 8-31 : non publiés (extraits du
  firmware, sens inconnu). **La liste nomme des types pour lesquels ces objectifs n'ont pas de
  taille** (0x11, 0x12, 0x13, 0x17, 0x18, 0x23, 0x24, 0x27) : un boîtier qui en envoie un bloque
  l'objectif (§ 2.6). La liste ne veut pas dire « envoie-le-moi », comme le dit `protocol.md` § 7.1
  pour l'AF 135.
- Les dix autres modèles : non lus.

**Réponse `0x07`** (35 octets).

| Offset | Champ | AF 135 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 12) | Autres modèles (analyse statique, non observé) |
|---|---|---|---|
| 0 | `01`, un objectif natif (`protocol.md` § 7.7) | `01` | 14 A : `01` ; autres non lus |
| 1-2 | `03 70` (§ 1.2) | `03 70` | `03 70` sur les onze |
| 3-4 | inconnu | `01 00` | 14 A : non publié (extrait du firmware, sens inconnu) |
| 5-6 | version du firmware, octet de poids fort en premier | `01 05` | 24 `02 05`, 24 A `03 05`, 14 A `03 27` ; autres non lus |
| 7 | inconnu | `00` | 14 A : non publié (extrait du firmware, sens inconnu) |
| 8 | le `A0` de weiziqian sur tout appareil (`protocol.md` § 7.7) | `00` | 14 A : `A0` |
| 9-10 | LensType2 (§ 1.1) | `08 00` | § 1.1 |
| 11-14, 19-33 | inconnu | zéros | non publié (extrait du firmware, sens inconnu) |
| 15-18 | la constante commune à tout objectif (`protocol.md` § 7.7) | `60 92 86 5E` | non lu |

- L'AF 75 construit l'offset 1 avec un bit 7 hérité de la RAM, dont la valeur n'est pas établie ; les
  six modèles les plus récents construisent la réponse une fois, au démarrage (analyse statique, non
  observé).
- Notre carte lit les offsets 0-1 et 9-10 (`4_Firmware/components/session/lens_rx.c`, `lens_rx_id()`).

**Réponse `0x08`** (202 octets). AF 135, sur le fil : offsets 0-3 `BF 11 00 19`, f/1.8 à f/22.6
(`4_Firmware/traces/sy135-2026-09-20-full.txt` lignes 15-18 ; `protocol.md` § 7.8) ; les 198 autres
octets sont dans les mêmes lignes, sens inconnu. Une condition change la réponse (analyse statique,
non observé) : un boîtier qui s'annonce avec la signature `0x01` du § 5.3 nommée d'après l'a6000,
alors que la position du commutateur est configurée APERTURE à ce moment, reçoit l'ouverture la plus
fermée égale à la plus ouverte (offsets 2-3 = offsets 0-1) et trois autres champs changés (offsets
20, 25, et le quartet bas de 26). Autres modèles : non lus.

**Réponse `0x09`** (12 octets). AF 135 : onze zéros (`4_Firmware/traces/sy135-2026-09-20-full.txt`
ligne 23). Sur les six modèles les plus récents, le gestionnaire ne fait que répondre ; son contenu
n'est pas publié (analyse statique, non observé). Sur le V-AF 24, le gestionnaire recharge aussi un
drapeau d'accessoire depuis son EEPROM (§ 7.2, note 4).

**Réponse `0x0B`** (3 octets) : `0B <offset 0 de la requête> <x>`. AF 135 : `x` = `00`, `0B 60 00`
(`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 21). 14 A et 14 P : `x` n'est pas le `00` du
135 ; sa valeur n'est pas publiée (extraite du firmware, sens inconnu) (analyse statique, non
observé).

**Réponse `0x0D`** : `0D 01` (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 25 ; 14 A : analyse
statique, non observé). Ce que la requête sélectionne : § 2.4.

**Réponse `0x10`** : `10 00` (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 35). Elle vaut
`10 00` quelle que soit l'issue du homing (§ 3).

**Réponse `0x3F`** (66 octets) : offset 0 = `00`, le nom du § 1.1 à partir de l'offset 1, complété
par des zéros (`traces/firmware2_ring.txt` lignes 17-18 pour l'AF 135). Sur les six modèles les plus
récents, le nom n'est pas terminé, et le reste du tampon de 66 octets est nul sur le 24 A, le 85, le
35 P et le 14-24, et écrit par aucun code sur le 24 et le 75 (analyse statique, non observé). Un
lecteur s'arrête au premier zéro ou à l'offset 64, comme notre carte (`lens_rx.c`, `name_3f()`).

**Les blocs `0x3B`** (L→B, 492 octets, classe 3) : après un `0x3A` dont l'offset 0 était nul, l'AF 135
copie l'un des sept blocs de 488 octets d'une table, choisi par les offsets 0-1 de la requête
`0x3B` ; le 14 A a six blocs de ce genre. Le contenu des blocs n'est pas publié (analyse statique,
non observé). Notre carte n'envoie ni `0x3A` ni `0x3B`.

---

## 2. La session de l'AF 135, vue de la monture

Analyse statique du firmware 1.06, non observé, sauf là où une capture ou le code est cité.
Le 14 A, lu de la même façon, garde cet automate avec les écarts du § 8.1 ; les autres modèles n'ont
pas été lus comme automates. Le faux AF 135 met en œuvre cette section
(`4_Firmware/sim/lens135.c`, `l135_vd()`, `l135_byte()`, `l135_body_cs()`, `l135_advance()`, et les
simplifications S1 à S15 de son en-tête).

### 2.1 Trois machines, et aucune garde

**Analyse statique du firmware 1.06 de l'AF 135, non observé sauf là où une capture est citée.**

L'AF 135 n'impose pas les règles d'admission init/flux du Tamron : les messages d'init pris en charge peuvent être servis pendant le flux. Une capture contient 29 messages `0x05` pendant l'init (`4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 8–41). Ne pas prendre l'acceptation d'une requête d'init pour la preuve que l'objectif ne diffuse plus son flux.

Après la mise sous tension, le lien démarre à 750 000 bauds, le flux et le mode service sont désactivés, et le focus n'est pas référencé avant le homing. La négociation du lien, la sélection du flux et un mouvement en cours sont des conditions séparées : basculer le flux ne réinitialise pas tout l'objectif. Leurs effets observables sont décrits ci-dessous.

### 2.2 Le lien

**Analyse statique, non observé, sauf les captures citées.**

Utiliser la poignée de main de `protocol.md` § 2. La réception de l'AF 135 devient disponible pendant cette poignée de main ; le 14 A diffère (§ 8.1). Un objectif laissé alimenté peut répondre au `0x01` sans refaire la poignée de main (`4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 7–9 ; `sy135-2026-09-20-reboots-0x10-stall.txt`, ligne 108).

`0x0C` demande un changement de vitesse suivi d'une courte poignée de main CS. Le débit de 1,5 Mbaud choisi persiste à travers la veille jusqu'à la coupure de l'alimentation. Basilisk n'émet pas cette commande.

`0x16` demande l'extinction et peut attendre indéfiniment l'arrêt du mouvement avant `16 00`. La veille n'est pas une réinitialisation à froid ; un réveil ultérieur ne rétablit pas la vitesse par défaut et n'efface pas le mode service. La correspondance de l'entrée de réveil avec un contact de la monture n'est pas établie. Basilisk refuse `0x16` parce que ses effets persistants diffèrent d'un modèle à l'autre (§ 7.2).

Ne pas superposer les transitions du lien : l'acceptation d'une autre requête ne prouve pas qu'une transition précédente est finie.

### 2.3 Le `0x0A` : disposition, moteurs, et bascule du flux

**Analyse statique, non observé, sauf les captures citées.**

`0x0A` peut arrêter les deux moteurs, annuler un `0x1D` actif sans son accusé, suspendre le flux d'état et recalculer sa disposition. La réponse renvoie l'écho de la requête. Des masques non nuls activent les blocs de flux choisis ; des masques tout à zéro laissent le flux arrêté. Ce n'est pas la bascule de phase du Tamron.

La capture de l'AF 135 montre une réponse 6 ms après la requête (`4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 38–39). Les masques demandés `FF 7F … 3F` produisent un `0x05` de 97 octets et un `0x06` de 40 octets (`sy135-2026-09-20-dump05.txt`, lignes 5 et 11). La disposition de 109 octets d'avant un premier `0x0A` est un constat statique, pas une variante observée dans ce corpus de captures.

Pendant un homing, `0x0A` peut interrompre le mouvement de référence sans établir de référence valide. Le répéter alors qu'un `0x0A` précédent est en attente relance son traitement. Le traiter comme une commande qui change l'état, pas comme une requête idempotente. Basilisk l'utilise une fois dans l'init normale, et comme la tentative de réinitialisation douce explicitement définie après un `0x01` muet (`init.c`, `INIT0A`).

### 2.4 Ce qui cadence l'objectif : VD, créneaux, et la paire `0x03`/`0x04`

**Analyse statique, non observé.**

Le boîtier doit fournir la VD et la paire `0x03`/`0x04`. Pendant le flux, un `0x03` autorise un `0x05`, et un `0x04` autorise un `0x06` ; l'émission est planifiée par rapport à la VD. Manquer une fenêtre de planification peut reporter une réponse à la trame suivante. Sans VD, un boîtier ne peut compter recevoir ni l'un ni l'autre flux.

Pendant le flux, le traitement de l'ouverture a besoin du `0x03` et celui du focus et du homing a besoin du `0x04`. Flux arrêté, la VD fait aussi avancer le traitement correspondant. Un mouvement déjà commencé peut aller jusqu'à sa cible après que le boîtier a cessé de fournir la VD. Arrêter l'horloge n'est donc pas une commande d'arrêt du focus. Un mouvement de homing de l'iris peut démarrer sans VD ; affirmer en bloc qu'aucun moteur ne peut bouger sans elle est faux.

Les bits 0–1 de l'offset 0 du `0x0D` sélectionnent respectivement 60, 50, 48 et 60 Hz. L'objectif ne déduit pas la cadence réelle de la VD de ces bits : fournir une horloge cohérente avec la cadence déclarée. À 60 Hz, les créneaux de réponse sont espacés d'environ 2083 µs.

Le bit 1 de l'offset 3 du `0x04` touche la politique d'arrêt du mouvement : quand il est mis, un mouvement est plafonné à environ 121 périodes de VD. C'est une dépendance temporelle visible du boîtier, pas une garantie générale que toute opération de focus se termine en deux secondes. Les champs concernés sont dans `protocol.md` § 7.4.

### 2.5 Les réponses, et le verrou d'émission

**Analyse statique, non observé, sauf les temps cités.**

Sérialiser les requêtes. Des réponses de classe 2/3 qui se chevauchent peuvent être perdues pour de bon ; deux messages d'init groupés dans une même trame peuvent ne donner que la première réponse. Les réponses standard et les réponses ou notifications `0x40` se disputent l'émission. Garder BODY_CS haut peut retenir à la fois les réponses et les flux.

| Réponse | Condition de fin visible du boîtier |
|---|---|
| `0A …` | Moteurs arrêtés et disposition choisie ; l'analyse statique indique une attente bornée jusqu'à 200 ms |
| `10 00` | Fin d'un chemin de homing, pas la preuve d'une référence réussie (§ 3) |
| `16 00` | Mouvement d'extinction fini, potentiellement sans borne |
| `34 …` | Déplacement lancé, pas forcément arrivé |
| `40 …` | Différée ; certaines opérations attendent le mouvement |
| `17 xx yy` | Notification d'erreur ; son absence ne prouve pas le succès |

Dans les anciennes captures en mode service, les réponses ordinaires prenaient 5–6 ms, le `0x08` de 202 octets 9 ms, et les réponses de service au moins 61–62 ms. Un déplacement de focus de service a pris 141 ms (`4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 8–25, 42–43, 178–187, 387–393). Ce sont des observations de cette session, pas des échéances universelles. L'émetteur attend BODY_CS bas et signale l'émission par LENS_CS (`protocol.md` § 1.4).

### 2.6 Trames erronées et types inconnus

**Analyse statique, non observé.**

Des trames mal formées peuvent être ignorées sans réponse de refus. Un type de message non pris en charge, ou une suite de sous-messages mal dimensionnée, peut laisser le firmware étudié sans réponse jusqu'à la coupure de l'alimentation. Aucune trace du projet ne montre cette défaillance, et la référence publique ne donne pas de recette pour la provoquer.

Utiliser les tailles et les sens exacts de `protocol.md` § 4 ; ne pas déduire qu'un objectif peut accepter un type du seul fait qu'il l'émet. Les types inconnus ne sont pas des points d'extension. Le silence ne distingue pas une trame perdue, une réponse chevauchée, une autre vitesse de lien ou un objectif qui ne répond plus. Le contrôleur a besoin de son propre délai d'attente borné et de sa propre politique de reprise.

### 2.7 Aucun délai de session ; un objectif laissé alimenté

- **Rien dans l'objectif ne réagit à un boîtier muet** : aucun délai ne le sort du flux, ne le ramène à
  la poignée de main ou à la veille. Flux actif et sans `0x03`/`0x04`, il n'envoie rien et ne traite
  rien ; il attend.
- **Face à une init complète pendant qu'il diffuse son flux** (un boîtier qui a redémarré sans couper
  son alimentation) : la poignée de main n'obtient rien ; chaque message d'init est servi ; le `0x10`
  lance un homing qui cale sans `0x03`/`0x04` (§ 3.1) ; le `0x0A` final arrête les moteurs et
  rallume le flux avec la nouvelle disposition. Captures : `4_Firmware/traces/sy135-2026-09-20-full.txt`
  lignes 7-41 et `4_Firmware/traces/sy135-2026-09-20-reboots-0x10-stall.txt` lignes 108-132.
- **Seule une coupure d'alimentation** remet à zéro la vitesse du lien, le mode service (§ 6.5) et un
  répartiteur bloqué.
- **Le « `0x01` sans réponse »** a été capturé : le `0x01` n'obtient rien alors que les messages
  suivants reçoivent leur réponse (`4_Firmware/traces/sy135-2026-09-20-reboots-0x10-stall.txt` lignes
  537-543 ; `4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` lignes 123-127). Un blocage est
  exclu, puisque l'objectif répond ensuite. Le code offre deux causes passagères, une réponse perdue
  par le verrou et une trame avalée par un analyseur désynchronisé ; les captures ne disent pas
  laquelle.

### 2.8 Ce qu'un boîtier peut observer de l'état

- Des `0x05`/`0x06` qui reviennent pour ses `0x03`/`0x04` : le flux est actif.
- L'écho d'un `0x0A` : ce `0x0A` a été servi ; il ne dit rien du flux d'avant.
- Pas de réponse : indécidable (§ 2.6).
- Aucune réponse ne publie l'état d'un homing ; seul `10 00` marque sa fin, et il ne dit pas s'il a
  réussi (§ 3).

---

## 3. Homing : `0x10`

### 3.1 L'AF 135

**Analyse statique du firmware 1.06, non observé sauf les captures ci-dessous.**

`0x10` demande un homing ; le bit 2 de l'offset 0 choisit le chemin de l'iris et le bit 3 celui du focus. Sans aucun des deux bits, la requête peut ne produire ni action ni réponse. Réémettre `0x10` pendant un homing le relance. Pendant le flux, continuer à envoyer `0x03`/`0x04` et la VD pour que le homing puisse progresser (§ 2.4).

Les délais `10 1F` → `10 00` observés sont de 527, 663, 675 et 757 ms (`4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 27–35 ; `sy135-2026-09-20-reboots-0x10-stall.txt`, lignes 332–333 et 854–855 ; `sy135-2026-09-20-astro-normal.txt`, lignes 241–251). D'autres sessions capturées n'ont aucune fin en huit secondes après un redémarrage, l'objectif resté alimenté ; ces journaux n'enregistrent pas toute l'activité de VD et de paires, si bien qu'ils appuient l'explication par le cadencement sans la prouver à eux seuls.

Les positions publiées peuvent balayer ou sauter pendant que l'objectif se référence. `10 00` n'est pas une indication de succès inconditionnelle : l'analyse statique trouve des chemins d'échec qui l'envoient quand même, et d'autres échecs qui ne produisent aucune fin. Vérifier ensuite la position, les bornes et l'état du mouvement ; ne pas recopier la procédure de homing interne de l'objectif dans un contrôleur côté boîtier.

Un homing du focus de service peut aussi finir par `10 00` sans `0x10` préalable (`sy135-2026-09-20-reboots-0x10-stall.txt`, lignes 547–549). Éviter les commandes sans rapport pendant le référencement ; `0x0A` peut l'interrompre (§ 2.3).

### 3.2 Où le focus se pose après un homing

- **Sans mode service**, l'analyse du 1.06 met le focus à 16384 (`0x4000`) à la fin du homing, avant
  le `10 00` ; **après un `'M'`** (mode service, § 6.5), à 14623 (`0x391F`), qui est aussi l'origine
  infini de sa table de distances (analyse statique, non observé ; le faux :
  `4_Firmware/sim/lens135.c`, `POS_REST`, `POS_THRESH_LO`).
- **Sur le fil**, les deux valeurs apparaissent : 14623 après un `10 1F`
  (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 34 ; `traces/firmware1_ring.txt` ligne 44),
  16384 après un `'F'` `0x32` (`4_Firmware/traces/sy135-2026-09-20-reboots-0x10-stall.txt` ligne 149).
  Ces sessions ont tourné sur un objectif laissé alimenté par un firmware de carte qui envoyait `'M'`
  à chaque démarrage, si bien que le mode service était probablement mis dans toutes ; le 1.05 et le
  1.06 peuvent différer ici, ou la position a un autre auteur. Non établi.
- **En mode astro** (§ 5.6), le homing ne pose rien, et l'objectif revient de lui-même à sa marque à
  la 61e VD après le `10 00` : sur le fil, environ 1,0 s après la réponse, de 14550 jusqu'à 14820 puis
  redescendant à la marque 14620, un dépassement de 200 pas
  (`4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` lignes 264-287).

### 3.3 Les autres modèles

**Analyse statique, non observé.**

Le comportement du homing dépend du modèle. Certains modèles étudiés font leur mouvement de repos avant la réponse ; l'AF 85 II a un chemin d'échec qui répond alors que le mouvement continue, et le 14–24 peut bouger après la réponse pour maintenir sa distance de focus dépendante du zoom. Le réveil après une veille peut restaurer une position précédente au lieu de la position de repos d'un démarrage à froid.

Ne pas coder de constantes de repos par modèle, ni tenir la fin du `0x10` pour la preuve d'une immobilité mécanique. Lire l'état et les bornes publiés. La séquence détaillée de l'AF 135 et ses temps ne se transposent pas aux onze autres images.

## 4. Déplacements du focus

Analyse statique, non observé, sauf là où une capture ou le code est cité. L'AF 135 est la
référence ; le § 4.2 et le § 8 donnent les autres modèles.

### 4.1 Un drapeau par ordre

Chaque ordre de focus a son propre drapeau de tâche, relevé au traitement de la trame (§ 2.4) ; il
n'y a pas de tâche unique écrasée par chaque ordre comme sur un Tamron (`tamron.md` § 4.1).

| Ordre | Relevé | Fin et accusé |
|---|---|---|
| `0x1D` | calcule une cible, la borne (§ 4.3), arme le déplacement, qui démarre à la VD suivante | `1D 00` quand le moteur s'arrête |
| `0x1F` | un automate (`protocol.md` § 7.4.3) | `1F 00` à la fin, ou sur une échéance de 1,2 s |
| `0x3C` | va jusqu'à la limite logicielle du côté du signe des offsets 1-2 ; l'octet de direction vient de l'offset 0, bits 2-3 | `3C xx 00 00` quand la limite est atteinte |
| `0x1C` | arrêt, puis attente de l'immobilité | `1C 00` une fois immobile ; après 1,2 s, un arrêt forcé, un `0x17`, et `1C 00` |
| `0x34` | un déplacement absolu ou relatif (§ 4.6) | sa propre réponse `34 …`, pas d'accusé dans le flux |
| `0x22`, `0x2E` | convertis aussitôt, aucune tâche touchée | `22 vL vH`, `2E vL vH` après un `0x06` ultérieur |

### 4.2 `0x1D` : unités refusées, et les constantes des bits 6-7

Les drapeaux de l'offset 3 ont la disposition de `protocol.md` § 7.4.2, sur les douze modèles.

| Champ | Samyang (AF 135 ; les autres là où c'est dit) |
|---|---|
| bits 0-1, unité | 0 = pas moteur ; 2 = la valeur multipliée par une constante que l'objectif recalcule (une unité « profondeur ») ; 3 = unité de distance Sony (`protocol.md` § 8.3), convertie ; **1 = refusée** : l'ordre finit sans mouvement et est accusé **`1D 00`**, en absolu comme en relatif. En unité 3, la valeur `0x1C0` est traitée comme une cible spéciale sur le 14 P, le 14 A, le 24, le 24 A et le 75 ; son sens n'est pas établi |
| bit 2 | 0 = absolu, 1 = relatif : cible = position + la valeur signée ± la moitié de l'amplitude d'oscillation, puis bornée. Sur les modèles STM32, la base d'un déplacement relatif est **la dernière cible commandée**, pas le codeur |
| bit 3 | attente : tant que l'offset 11 du dernier `0x03` n'est pas nul, l'ordre reste en attente, trame après trame ; le test n'est atteint que quand l'offset 10 du `0x03` vaut 1 ou qu'un cycle est en cours. Pareil sur les modèles STM32. Avec le `0x03` de notre carte (offset 11 toujours à 0), l'ordre démarrerait aussitôt (`drive.c` ; `protocol.md` § 7.3) |
| bits 4-5 et offset 2 | amplitude d'oscillation, **en relatif seulement** : échelle 0 = l'octet brut, 2 = mis à l'échelle par la constante de profondeur, divisé par 16 ou par 32 selon le profil de boîtier (§ 5.3). Le 85 II et le V-AF 24 ont trois échelles choisies par l'ouverture |
| bits 6-7 | Le comportement de côté d'arrivée dépend du modèle ; ne pas recopier les constantes de compensation internes dans le boîtier. Les écarts cible/relecture capturés sur l'AF 135 sont listés ci-dessous. |
| vitesse | Pas portée par `0x1D` ; touchée par des champs du `0x03` et par le profil de boîtier. Aucune vitesse physique n'est établie par une constante numérique interne. |

- **Un `0x34` change le profil de vitesse des `0x1D` ultérieurs** (§ 4.6).
- **Sur le fil**, l'AF 135 bouge sur `1D lo hi 00 00`, l'ordre qu'envoie notre carte (`drive.c`,
  `drive_goto()`), et s'arrête à quelques pas de la cible : 15359 → 15354, 25726 → 25731, 26995 → 27000,
  15354 → 15349 (`traces/samyang.txt` lignes 36-38, 47-49, 76-78, 85-87), 24384 → 24381
  (`traces/firmware2_ring.txt` lignes 42-44). La compensation des bits 6-7 = `00` en est la cause
  probable ; le faux ne la modélise pas (`lens135.c`, en-tête, S6).

`protocol.md` § 7.4.2 renvoie ici.

### 4.3 Bornes et limites

**Analyse statique, non observé sauf les captures ci-dessous.**

Les cibles peuvent être bornées en silence à des limites internes. L'interface utile pour le boîtier est la paire basse/haute **publiée** aux offsets 7–10 du `0x06`. Sur l'AF 135 du banc, ces champs valent 13873 et 30738 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt`, ligne 11 ; `traces/samyang.txt`, ligne 38). Le homing et le mouvement à la bague peuvent aller plus loin : 13723 et 30988 apparaissent dans les captures (`sy135-2026-09-20-full.txt`, lignes 30 et 32 ; `traces/195_samyang.txt`, ligne 186).

Ce sont des observations d'un objectif, pas des constantes à coder pour un modèle. Un limiteur peut restreindre davantage le mouvement dans des conditions propres au modèle. Lire à la fois la position et l'état ; ni l'acceptation d'une cible ni un accusé ne prouvent l'arrivée. Basilisk resserre la plage publiée de cinq pas de plus (`lens_rx.c`, `LIMIT_MARGIN`).

### 4.4 Accusés et éviction

- **Place** : après le `0x06`, dans la même trame de classe 1 (`protocol.md` § 7.6.1). Sur le fil :
  `1D 00` après les 40 octets du `0x06` (`traces/samyang.txt` lignes 38, 49, 58 ;
  `traces/firmware2_ring.txt` ligne 44).
- **Trois au plus par trame**, dans l'ordre 1D, 1F, 22, 2E, puis 1C et 3C s'il reste de la place ; un
  quatrième `1C` ou `3C` attend la trame suivante, un quatrième parmi `1D`, `1F`, `22`, `2E` est perdu.
  Plusieurs fins de même sorte avant un même `0x06` donnent un seul accusé.
- **Valeurs** : `1D 00`, `1F 00`, `1C 00`, toujours (l'octet n'est écrit qu'au démarrage) ;
  `3C xx 00 00`, bits 0-1 de `xx` = la direction reçue. **Il n'y a pas d'accusé d'échec** : une unité
  refusée donne `1D 00` elle aussi.
- **Éviction** :

  | En cours | Reçu | Effet |
  |---|---|---|
  | `0x1D` | `0x1D`, `0x1F`, `0x3C`, `0x1C` | l'ancien est accusé `1D 00`, le nouveau prend sa place |
  | `0x1D` | `0x22`, `0x2E` | rien n'est évincé ; les deux accusés arrivent |
  | `0x1D` | `0x34` | le drapeau n'est pas touché : le `0x1D` est accusé à la fin du déplacement du `0x34` |
  | `0x1D` | `0x0A` | **moteurs arrêtés, `0x1D` annulé sans accusé** (§ 2.3) |
  | `0x3C` | `0x1D`, `0x1F`, `0x3C`, `0x1C` | l'ancien reçoit son accusé |
  | `0x1F` | `0x1D`, `0x3C` (et un nouveau `0x1F` sur le 14 A) | **le `0x1F` est perdu, sans accusé** |
  | `0x1F` | `0x1C` | `1F 00` |

- **Un `1D 00` ne prouve ni l'arrivée ni le succès** : il peut accuser un ordre remplacé pendant que
  le suivant court encore. Comparer la position publiée à la cible.
- **Aucun `0x1C` n'est nécessaire entre deux `0x1D`.** Sur le fil, l'AF 135 reçoit un `0x1C` seul dans
  une trame de classe 1 d'un firmware de carte antérieur (`4_Firmware/traces/sy135-2026-09-20-full.txt`
  ligne 391).
- Le 14 A accuse et évince de la même façon (§ 8.1).

### 4.5 `0x1C`

Il évince les ordres en cours (§ 4.4), arrête, attend l'immobilité jusqu'à 1,2 s, et accuse `1C 00` ;
au-delà de 1,2 s, un arrêt forcé, un `0x17` et `1C 00`. Un `0x1D` reçu dans le même tour de la boucle
de l'objectif que le début de l'arrêt est probablement abandonné et accusé `1D 00` (déduit de l'ordre
des appels).

### 4.6 `0x34`

- Champs : `protocol.md` § 7.18 ; l'offset 4 borne une cible absolue à offset 4 × 384 / 17 pas de la
  position courante.
- Lancé au traitement de trame suivant (le `0x04` suivant en flux) ; la réponse `34 …` part **dès que
  le déplacement est lancé**, pas quand il finit.
- **Il met un mode qui change le profil de vitesse de chaque `0x1D` ultérieur.** Le mode n'est effacé
  que quand un `0x05` est construit alors que le bit 4 de l'offset 12 du dernier `0x03` est à zéro ;
  flux arrêté, aucun `0x05` n'est construit et le mode reste. Notre carte n'envoie jamais `0x34`, et
  son `0x03` porte le bit 4 pendant 30 paires après chaque `0x1D` (`drive.c`, `AF_FRAMES`).
  `protocol.md` § 7.18 renvoie ici.

### 4.7 `0x1F`, `0x3C`, `0x22`, `0x2E`

- `0x1F` : `protocol.md` § 7.4.3 donne la lecture de chaque champ par l'AF 135.
- `0x3C` : jusqu'à la limite logicielle du côté du signe ; l'accusé est envoyé quand la limite est
  atteinte (§ 4.4).
- `0x22`, `0x2E` : conversions entre pas moteur et unité de distance Sony par la table de distances
  de l'objectif (non publiée) ; `0x0700` = infini (`protocol.md` § 7.4.4, § 8.3).

### 4.8 Ce que l'AF 135 publie de son focus dans le `0x06`

Sur le fil, avec les masques `FF 7F … 3F` :

| Offset | Champ | Captures |
|---|---|---|
| 0 | bits 0-2 = 2 ; bit 3 = position ≥ 29988 ; bit 4 = position ≤ 14623 ; bit 5 = à la limite logicielle haute ou au-delà ; bit 6 = à la basse ou en deçà | `12` au repos à 14623 (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` ligne 11) ; `02` à 15354 (`traces/samyang.txt` ligne 38) ; `52` à 13723 (`traces/195_samyang.txt` ligne 186) ; `0A` à 30473 (même fichier, ligne 336). Le sens des seuils des bits 3-4 n'est pas établi |
| 1 | bit 1 = la position a augmenté depuis le `0x06` précédent, bit 2 = elle a diminué | `02` pendant que la bague fait monter le focus (`traces/195_samyang.txt` lignes 126-146) |
| 2-3 | position, pas moteur | ci-dessus |
| 7-8, 9-10 | les limites basse et haute publiées (§ 4.3) | 13873, 30738 |
| 20-21 | la position de la trame précédente, dans ces captures : égale aux offsets 2-3 au repos ; en retard d'un `0x06` pendant que le focus bouge | `traces/195_samyang.txt` lignes 126 et 131 |
| 32-38 | non nuls pendant que le focus bouge, nuls au repos (`protocol.md` § 7.6) | `traces/195_samyang.txt` lignes 126-146 et 161 |
| 39 … | accusés (§ 4.4) | `traces/samyang.txt` ligne 38 |

- Quel échantillon portent les offsets 20-21 et 32-38 dépend aussi du profil de boîtier (§ 5.3) : le
  précédent avec le profil d'un NEX-7 ou d'un `0x08` sans les bits 1-2, le courant sinon (analyse
  statique, non observé). Le profil de boîtier de la capture `traces/195_samyang.txt` n'y figure pas.
- Dans le `0x05`, l'AF 135 met le bit 6 de l'offset 22 pendant que le focus bouge, ici mû par la bague
  (`traces/195_samyang.txt` ligne 124 : `C0` ; ligne 4 : `80` au repos), et publie la distance aux
  offsets 20-21 (mêmes lignes). `protocol.md` § 7.5 donne les autres champs.

### 4.9 L'iris

- **Cible continue** : chaque `0x03` range ses offsets 3-4 comme cible d'ouverture (les offsets 5-6 ne
  sont pas lus) ; le traitement de l'iris la convertit en pas et bouge si l'indice de pas change ; le
  bit 3 de l'offset 12 choisit le profil de mouvement. Le mouvement démarre à une VD (§ 2.4).
- **`0x1B` commande l'iris**, aussitôt, et répond aussitôt par 11 octets, avant que l'iris n'arrive
  (`protocol.md` § 7.17).
- **Pas d'accusé d'iris** dans le flux.
- Avec l'ouverture native du § 5.5 et le profil a6000 seulement, l'objectif prend sa cible à la bague
  à la place.

---

## 5. La bague, les commutateurs, et ce que l'objectif lit du boîtier

### 5.1 Les commandes du fût, modèle par modèle

Analyse statique, non observé, sauf là où une capture est citée.

| Modèle | Bouton | Commutateur Custom | Limiteur | Comment le boîtier les voit |
|---|---|---|---|---|
| AF 135 | oui | 2 positions, M1 (haut) et M2 (bas), configurables | 3 positions | `0x05` offset 64 bit 3, offset 62 bit 1, offset 60 ; notifications `'W'` après `'M'` (§ 6.4) |
| V-AF 24 | oui | oui | non | `0x05` ; `'W'` 01, 02, 03 |
| AF 35-150 | deux (deux préréglages) | un commutateur à 3 positions, et un commutateur MF physique | non lu | `0x05` ; pas de `'W'` |
| AF 16 | non signalé | oui | non | `0x05` ; `'W'` 02, 03 |
| 14 A, 14 P | non | non | non | offsets 62 bit 1 et 64 bit 3 toujours à 0 ; pas de `'W'` |
| 24, 24 A | oui | 2 positions | non trouvé | `0x05` offset 64 bit 3, offset 62 bit 1, offset 60 ; pas de `'W'` |
| 75 | non trouvé | 2 positions | non trouvé | `0x05` ; pas de `'W'` |
| 85 II | oui | 2 positions | non | `'W'` 01, 02, 03 et le `0x05` |
| 35 P | aucun notifié | aucun (mode MF, mode LED et mode custom sont des réglages en flash) | non | `0x05` |
| 14-24 | oui | AF/MF | non trouvé | `0x05` ; le zoom est lu par une entrée analogique |

« Non trouvé » veut dire qu'aucune entrée n'est lue et qu'aucune chaîne n'y renvoie : une absence
constatée, pas prouvée.

- **AF 135, sur le fil** : le bouton est le bit 3 de l'offset 64 du `0x05`, `08` pendant l'appui
  (`traces/195_samyang.txt` lignes 865 et 875 ; `traces/samyang.txt` lignes 52-53) ; le commutateur est
  le bit 1 de l'offset 62, `03` dans une position configurée MF, `01` sinon
  (`4_Firmware/traces/sy135-2026-09-20-dump05.txt` lignes 5 et 7 ; `traces/195_samyang.txt` ligne 395).
- **Le bit du bouton** suit 16 échantillons consécutifs de la boucle de l'objectif ; la notification
  `'W'` 01 part sur le premier échantillon brut, dans tout mode.

### 5.2 Le commutateur Custom de l'AF 135, et son forçage

**Analyse statique du firmware 1.06 de l'AF 135, non observé.**

L'octet persistant du commutateur porte M1 dans le quartet haut et M2 dans le quartet bas, chacun 0 = APERTURE, 1 = AF, 2 = MF. L'affectation d'usine documentée est M1 = AF, M2 = APERTURE. Le lire et l'écrire passe par l'interface restreinte `P/FA` et `P/38` (§ 6.3).

Un profil de boîtier peut forcer une affectation temporaire indépendamment de l'octet rangé. Le bit 2 de l'offset 0 du `0x08` touche ce comportement ; l'activer plus tard ne rétablit pas forcément la configuration rangée avant un cycle d'alimentation. Basilisk envoie `08 06` suivi de sept octets nuls aux objectifs Samyang reconnus (§ 5.3).

Le bit 1 de l'offset 62 du `0x05` rapporte la condition MF effective ; il ne distingue pas AF d'APERTURE. L'analyse associe la position haute du commutateur à M1 ; cette affectation physique reste à vérifier. Vérifier le comportement réel de la bague après un changement de Custom et un cycle d'alimentation, plutôt que de tenir un octet rangé seul pour la preuve du résultat physique.

### 5.3 Ce que l'objectif lit du boîtier : boîtiers « anciens » et « modernes »

Analyse statique de l'AF 135, non observé ; les codes sont ceux que l'AF 135 compare.

**La requête `0x01`.** Trois signatures, comparées octet par octet :

| Offsets de la requête | Valeur | Effet | Nom dans les chaînes du firmware |
|---|---|---|---|
| 6-8 | `FF 7F 00` | le profil « a6000 » (ci-dessous) | `a6000` |
| 6-8 | `FF 01 00` | arme le forçage du § 5.2 | aucun |
| 8-10, si 6-8 ne valent pas `FF 01 00` | `FF EF FF` | le profil « a7r4 » : la vitesse du `0x1D` devient `0x100` | `a7r4` |

- Le `0x01` du NEX-7 et de notre carte porte `FF 01 00` aux offsets 6-8 (`protocol.md` § 6.1).
- Les drapeaux a6000 et `FF 01 00` ne sont effacés que par un `0x08` avec le bit 2 de l'offset 0 ; le
  drapeau a7r4 n'est jamais effacé. **Ils survivent d'une session à l'autre tant que l'objectif reste
  alimenté.**
- `protocol.md` § 7.1 renvoie ici.

**La requête `0x08`.**

| Champ | Effet |
|---|---|
| offset 0, bit 2 (`0x04`) | efface les drapeaux a6000 et `FF 01 00` du `0x01` ; fait remplir au `0x05` ses offsets 96-107 (sens inconnu) |
| offset 0, bit 1 ou bit 2 | sans drapeau `0x01` restant, **lève le forçage du § 5.2** ; les offsets 20-21 et 32-38 du `0x06` portent l'échantillon courant au lieu du précédent ; l'échelle d'oscillation d'un `0x1D` relatif divise par 32 au lieu de 16 (§ 4.2) |
| offset 0, bit 1 (`0x02`) | lu seulement sur des chemins pris quand le `0x03` met le bit 3 de l'offset 12, ce que notre carte ne fait jamais |
| offset 1, quartet bas | un décalage, en entrées, de la table des ouvertures qui alimente les offsets 0-3 du `0x05` (le `21` du NEX-7 la décale d'une) ; sens non établi |
| offsets 4-5 | une identité de modèle de boîtier : le V-AF 24 la compare à `0x0933` (le NEX-7) et à `0x0C0C` ; l'AF 135 la garde sans la lire |
| offset 5 | une famille de boîtier : l'AF 135 met à l'échelle par elle une valeur de profondeur de champ (utilisée par l'unité « profondeur » du `0x1D` et du `0x1F`, et publiée aux offsets 13-14 du `0x06`) ; le V-AF 24 en dérive des noms de familles de boîtiers |

**Les profils qui en résultent** (colonnes : ce que le boîtier envoie) :

| | offset 0 du `0x08` = `00` (notre carte vers un non-Samyang) | NEX-7 (`C0 21 00 00 33 09 62 02`) | `02` | `06` (notre carte vers un Samyang) | `04` | signature a6000 |
|---|---|---|---|---|---|---|
| commutateur forcé (§ 5.2) | oui | oui | oui | **non** | **non** | non avec `02`, oui avec `00` |
| offsets 20-21, 32-38 du `0x06` | échantillon précédent | échantillon précédent | courant | courant | courant | courant avec `02` |
| offsets 96-107 du `0x05` | zéro | zéro | zéro | **remplis** | remplis | zéro |
| valeur de profondeur de champ | 0 | **non nulle** (offset 5 = 9) | 0 | 0 | 0 | non établie |
| ouverture de la bague appliquée à l'iris par l'objectif (§ 5.5) | — | — | — | non | non | **oui** |

- **Le firmware ne range pas les boîtiers en « anciens » et « modernes »** : il nomme deux signatures
  `0x01`, et le bit 2 du `0x08` est sa seule hiérarchie. « Moderne » est le mot de notre carte pour un
  `0x08` avec les bits 1 et 2 mis.
- **Avec le `0x03` qu'envoie notre carte** (bit 3 de l'offset 12 jamais mis, `0x1D` en unité 0,
  absolu, sans côté d'arrivée), les profils `02` et `06` ne diffèrent que par le forçage et par les
  offsets 96-107 du `0x05` : vitesses du focus, focus by wire, sensibilité de la bague, homing, marque
  et mode astro sont les mêmes.
- **Notre carte envoie `08 06` + 7 zéros à un Samyang reconnu**, `08` + 8 zéros sinon
  (`init.c`, `body08_flags()`), et le journalise (`7_Docs/PROTOCOL.md` § 2, « La bague »). Des
  firmwares antérieurs envoyaient `02` (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 14) et une
  fois `04` (`4_Firmware/traces/sy135-2026-09-20-reboots-0x10-stall.txt` ligne 115).
- **Les autres modèles PIC32** (24, V-AF 24) et le 35-150 ont les mêmes signatures `0x01` (le 24 et le
  35-150 sans a7r4) et le même rôle pour le bit 2 du `0x08` ; le V-AF 24 identifie le boîtier par les
  offsets 4-5 et lit, dans le profil a6000, un réglage de son EEPROM.

`protocol.md` § 7.8 et § 13 (« `0x08` flags ») renvoient ici.

### 5.4 La bague de mise au point : focus by wire

**Analyse statique, non observé sauf là où une capture est citée.**

Le comportement de la bague dépend de l'affectation effective du commutateur de l'objectif et du profil de boîtier. En MF, elle peut commander le focus en interne, tout en rapportant le mouvement et la position au boîtier. En mode ouverture, elle peut publier une ouverture demandée (§ 5.5). Un contrôleur doit distinguer un mouvement mené par l'objectif de sa propre requête en vol.

Pour l'AF 135, l'offset 60 du `0x05` porte une information de mouvement de la bague ; les offsets 17–19 portent la demande d'ouverture native et sa validité. Ce sont des signaux différents, pas des mesures interchangeables de la position de la bague. Leur décodage commun est dans `protocol.md` § 7.5. Le boîtier doit continuer de fournir ses entrées de flux et de cadencement normales pendant la session.

Les courbes d'accélération de l'objectif, l'accumulation des fronts de la bague, la mise à l'échelle de calibration et le calcul interne de la cible moteur ne sont pas nécessaires pour exploiter ces champs et sont omis. Leurs effets sont déjà représentés par l'état rapporté ; ne pas reproduire l'algorithme propriétaire de commande de la bague dans le boîtier.

### 5.5 L'ouverture native (position APERTURE)

**Analyse statique, non observé sauf là où les captures d'origine sont citées par `protocol.md` § 7.5.**

La bague affectée à APERTURE, l'AF 135 publie l'ouverture demandée aux offsets 17–18 du `0x05`, valide quand le bit 0 de l'offset 19 est mis. L'ouverture effectivement rapportée reste aux offsets 0–3. Un contrôleur ne doit pas confondre une demande de la bague avec l'ouverture déjà atteinte.

Le comportement effectif dépend du profil de boîtier (§ 5.3). Des impulsions de la bague peuvent coexister avec un changement de l'ouverture publiée ; appliquer les deux comme des changements indépendants compterait deux fois un même geste. Basilisk donne la priorité à une ouverture publiée qui change et fait taire l'interprétation des impulsions pendant une seconde (`ring.c`, `aperture()`, `PUB_US`). C'est une politique de la carte, pas une exigence du protocole de l'objectif.

La table propriétaire d'indice vers ouverture et son algorithme interne de mise à jour sont omis. Le code d'ouverture transmis et son bit de validité suffisent pour exploiter cette interface.

### 5.6 Le bouton et le mode astro (preset)

**Analyse statique, non observé sauf la capture citée.**

La fonction de préréglage native de l'objectif est distincte de la marque de Basilisk. Sur l'AF 135, un mode de préréglage natif peut cacher le bouton du fût au bit de bouton habituel du `0x05`, rappeler une position de façon autonome et ranger cette position de façon persistante dans l'objectif. Une capture montre une notification de bouton `'W'` alors que le bit habituel est à zéro, suivie d'un rappel (`4_Firmware/traces/sy135-2026-09-20-astro-normal.txt`, lignes 296–303).

Aucune réponse standard identifiée par ce projet ne rapporte le mode natif ni sa marque rangée. Les gestes de préréglage et de calibration natifs diffèrent d'un modèle à l'autre et peuvent écrire des données persistantes sans aucune commande de la monture. Leurs gestes d'usine, séquences d'effacement et algorithmes de mise en œuvre sont hors de cette référence d'interface ; pour les fonctions natives, suivre le mode d'emploi du fabricant de l'objectif.

La marque propre de Basilisk est rangée dans la NVS de la carte et a ses propres commandes. Sa politique d'approche est définie par le code de la carte (`mark.c`, `restore.c`), pas par l'hypothèse qu'un préréglage natif a été lu ou changé.

## 6. Le canal de service `0x40`

Analyse statique, non observé, sauf là où une capture ou le code est cité.

### 6.1 Le message

La requête et la réponse de service font toutes deux 19 octets, type compris : `40 <principale> <sous-commande> <16 octets de données>`, classe 2. La commande principale est une lettre ASCII. Cette enveloppe est observée dans `4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 42–43.

Un bit de capacité absent ne veut pas dire à lui seul que ce canal est absent : l'AF 135 le sert sans annoncer `0x40`. L'enveloppe ne rend pas les sous-commandes portables d'un modèle à l'autre. Les réponses peuvent être retardées, perdues par chevauchement avec des réponses standard, ou remplacées par des notifications spontanées (analyse statique, non observé). Sérialiser les opérations et établir le succès par la relecture effective de l'opération.

### 6.2 Les commandes principales, modèle par modèle

**Analyse statique, non observé.**

Les familles de commandes et leurs effets persistants varient selon le modèle et le firmware. Cette référence publie le sous-ensemble borné qu'utilise Basilisk (§ 6.3 et § 6.6), pas un catalogue des commandes de réglage usine. Reconnaître une famille Samyang ne suffit pas à autoriser une opération de configuration de l'AF 135.

### 6.3 Les commandes

**Portée :** analyse statique, non observé sauf là où la capture est citée. Ce sont des faits de protocole pour les modèles étudiés, pas une permission de sonder des objectifs quelconques.

| Principale / sous-commande | Sens d'interface | Preuve et limite |
|---|---|---|
| `'V'` / `00` | Version dans les octets de données 0–1, majeur puis mineur | L'AF 135 rend `01 05` dans `4_Firmware/traces/sy135-2026-09-20-full.txt`, lignes 43–44. Sur le 14–24, l'analyse trouve aussi un effet de bord sur le mode service. |
| `'F'` / `FA` | Position du focus, u16 little-endian dans les octets de données 0–1 | Même capture, lignes 178–188. Un échantillon différé n'est pas forcément une mesure fraîche d'arrivée. |
| `'F'` / `FB` | Cible du focus, u16 little-endian dans les octets de données 0–1 | Même capture, lignes 387–394. Les cibles sont bornées par l'objectif. Utiliser les limites rapportées, jamais des constantes extraites d'une image. |
| `'F'` / `32` | Homing du focus seul | Se termine par le `10 00` standard, pas forcément par une réponse `0x40` (§ 3.1). |
| `'M'` / `00`, `31` | Commandes du mode service et des notifications | Les captures historiques utilisent le mode service ; la session actuelle n'en a pas besoin (§ 6.5–6.6). |
| `'P'` / `FA` | Configuration du commutateur de l'AF 135 dans l'octet de données 7 de la réponse | Analyse statique du 1.06 ; la requête a aussi des effets de bord passagers. Faire un cycle d'alimentation après usage. |
| `'P'` / `38` | Affectation persistante M1/M2 de l'AF 135 | Analyse statique du 1.06. L'octet de données 0 vaut `0x30 + ((M1 << 4) | M2)`, chaque affectation 0 = AP, 1 = AF, 2 = MF. |

Pour les `P/FA` et `P/38` de l'AF 135, seul l'octet de données 0 de la requête est lu par les gestionnaires étudiés. Basilisk rejette `P/FA` quand cet octet vaut `0x53` et n'accepte `P/38` que pour les neuf paires d'affectation valides. Les quinze autres octets ne sont pas un canal pour des réglages supplémentaires. Un écho de `P/38` avec des données nulles **n'établit pas** que le rangement a réussi ; relire le réglage et vérifier après un cycle d'alimentation.

Ce contrat `P/38` ne se transpose pas aux autres objectifs Samyang. La carte reconnaît l'AF 135 par son LensType2 8 et ne vérifie pas la version du firmware de l'objectif. L'outil public est `5_App/tool_station/tool_station.py` ; l'interface USB est `7_Docs/PROTOCOL.md` § 3.1.

Toute sous-commande de service non listée reste hors de l'interface autorisée. Les opérations de calibration usine, de mise à jour du firmware et de réinitialisation peuvent écrire en mémoire persistante. Le message standard `0x34` pour le focus est distinct d'une sous-commande de service numérotée `0x34`.

### 6.4 Les notifications

- **`'W'`** (`0x57`), trames `0x40` spontanées après un `'M'` : octet de données 0 = `01` le bouton,
  `02` le commutateur passé en M1 (haut), `03` en M2 (bas), `04` à `06` le limiteur (AF 135
  seulement). Sur le fil : `'W'` 02 et 03 (`4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` lignes
  35-46), `'W'` 01 (`4_Firmware/traces/sy135-2026-09-20-full.txt` ligne 382). L'AF 135 n'envoie
  `'W'` 02/03 que si une entrée lue au démarrage le permet.
- **`'H'` et `'L'`** (`0x48`, `0x4C`) : la fourche du focus, à chaque front, en mode service hors d'un
  homing, jusqu'à un `'M'` `0x31` ; sur le fil avec une position dans les octets de données 0-1
  (`4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` lignes 28-29). Le 14 A les envoie depuis une
  interruption, et aucun `'W'`.
- Quels modèles envoient lesquelles : § 5.1.

### 6.5 Le mode service

**Analyse statique, non observé, sauf le contexte des captures historiques.**

Le mode service peut changer les positions de repos du homing, le comportement du limiteur, celui de l'iris et le cadencement des octets. La veille ne suffit pas à l'effacer ; couper l'alimentation de l'objectif. Les effets diffèrent d'un modèle à l'autre, y compris l'entrée par des commandes qui ressemblent à des lectures.

Les quatre captures de `4_Firmware/traces/` ont été faites avec le mode service activé par l'ancien firmware de la carte (`sy135-2026-09-20-full.txt`, lignes 52–56). Leurs temps et leurs positions de repos n'établissent donc pas le comportement en mode ordinaire. La session actuelle n'envoie pas `'M'` au démarrage. Aucune constante de calibration par modèle ni de profil moteur interne n'est nécessaire pour tenir compte de cette distinction.

### 6.6 Ce que notre carte envoie sur `0x40`

- `bench_core` laisse passer, **vers un Samyang reconnu seulement** : `'V'` `00`, `'F'` `FA`, `FB`, `0x32`,
  `'M'` `00` et `0x31` (`4_Firmware/components/bench_core/bench_core.c`, `svc_allowed()`), sans écriture persistante identifiée dans les chemins relus (§ 7.2) ; et, **vers l'AF 135 seulement**, `'P'`
  `0x38` et `'P'` `FA` (§ 7.4).
- La session n'envoie que `'P'` `FA` et `'P'` `0x38`, par la commande labo `CUSTOM`
  (`4_Firmware/components/session/cmd.c`, `CMD_LENS_CUSTOM` ; `7_Docs/PROTOCOL.md` § 3.1). Elle n'envoie
  aucun `'M'` : un 135 n'envoie de `'W'` que si un autre maître les a armées depuis sa dernière coupure
  d'alimentation.

---

## 7. Écritures en mémoire non volatile

### 7.1 Les mémoires

Les objectifs étudiés peuvent rendre persistants une configuration, des préréglages natifs et une calibration d'usine. Ces effets peuvent venir de commandes de la monture, du démarrage ou des propres commandes de l'objectif. Une liste blanche d'émission côté boîtier limite ce que le boîtier demande ; elle ne peut pas interdire chaque écriture interne qu'un objectif peut faire.

La disposition du stockage, les pages de flash, les copies de récupération et la mise en œuvre de la console d'usine ne font pas partie de cette référence d'interface publique.

### 7.2 La carte : modèle × chemin

**Analyse statique, non observé.** Cette section garde les conclusions sur les effets persistants nécessaires pour relire la liste blanche de la carte ; elle ne publie pas le catalogue des écritures usine.

| Chemin | Constat et portée |
|---|---|
| Messages standard émis par Basilisk | Aucune écriture persistante directe identifiée dans les chemins ordinaires relus. Le chemin d'état d'accessoire du `0x09` du V-AF 24 reste une incertitude explicite ; voir `bench_core.c`, commentaire de `listed_size()`. |
| Sous-ensemble de service historique autorisé `V/00`, `F/FA`, `F/FB`, `F/32`, `M/00`, `M/31` | Aucune écriture non volatile identifiée dans les gestionnaires relus, sur les douze images. Des effets passagers du mode service existent quand même. C'est une analyse, pas la preuve d'une absence universelle. |
| `P/38` de l'AF 135 | Écrit la configuration M1/M2 ; délibérément autorisée pour ce seul modèle et les valeurs valides du § 6.3. |
| `P/FA` de l'AF 135 | Lit le réglage, avec des effets de mode passagers. La requête permise exclut le sélecteur du banc d'usine. |
| Autres opérations de service | Des chemins de réglage, de réinitialisation ou de mise à jour peuvent écrire la flash ou l'EEPROM. Les opérations inconnues ou non listées restent refusées ; aucune permission d'un modèle à l'autre n'est déduite. |
| `0x14` / `0x15` standard | Opérations liées à la mise à jour, hors du jeu autorisé de la carte. |
| `0x16` standard | L'extinction n'est pas uniformément exempte d'écritures : l'analyse du V-AF 24 rapporte un réglage persistant d'accessoire ou de boîtier. Basilisk le refuse pour tout objectif. |
| Démarrage et commandes du fût | Certains modèles peuvent rendre persistants des réglages par défaut, récupérer des réglages ou ranger des préréglages natifs sans commande de la monture. Une commande d'émission bloquée n'empêche pas ces chemins autonomes. |

L'exception positive `P/38` et le refus par défaut sont le contrat public qui compte. Garder privée la liste des commandes d'usine ne rend pas inoffensifs les cas inconnus.

### 7.3 La limite de la preuve

La preuve couvre les images d'application et les chemins effectivement lus. Ce n'est pas une preuve formelle, et elle ne couvre pas les chargeurs d'amorçage. La couverture varie : les chemins d'écriture des modèles récents ont été suivis plus largement ; plusieurs conclusions sur les modèles anciens reposent sur des lectures de gestionnaires isolés. Certains chemins d'accessoire restent non résolus (§ 7.2).

Un constat statique est lié à la version de firmware listée. Une simulation réussie de la carte ne montre que le comportement codé dans ce modèle. Ni l'un ni l'autre n'étend la conclusion à une version d'objectif non examinée.

### 7.4 Notre défense

- **Une liste blanche, la dernière avant le fil.** `bench_core` est le seul appelant de la fonction
  d'émission de la carte ; une trame ne passe que si ses messages la pavent exactement avec les
  tailles de sa liste : `0x01 03 04 07 08 09 0A 0B 0D 10 1C 1D 3F`, et `0x40` vers un Samyang reconnu
  avec les sous-commandes du § 6.6. `0x0C`, `0x14`, `0x15`, `0x16`, `'X'` `0x34` et tout type ou
  sous-commande non listé sont refusés, comptés et signalés
  (`4_Firmware/components/bench_core/bench_core.c`, `listed_size()`, `allowed()`, `svc_allowed()` ;
  `4_Firmware/include/bsk_bench_core.h`). Ses tests restent
  (`4_Firmware/sim/test/test_bench_core.c`, `4_Firmware/sim/test/send_guard.sh`).
- **Une exception, décidée par le propriétaire du projet** : `'P'` `0x38` avec un octet de données
  `0x30 + (h << 4 | b)`, `h` et `b` de 0 à 2, et `'P'` `FA` avec un octet de données autre que `0x53`,
  **vers l'AF 135 seulement** (`bench_core.c`, `svc135_allowed()` ; la session le déclare par son
  LensType2 8, `init.c`, `init_recognize()`, `BSK_BENCH_SAMYANG135`). Les mêmes commandes écrivent
  d'autres objectifs Samyang avec un sens que personne n'a relu.
- **Son contrat** : `7_Docs/PROTOCOL.md` § 3.1, `CUSTOM READ` / `CUSTOM WRITE <h><b>` : un octet de la
  flash de l'AF 135, sa configuration du commutateur, et rien d'autre ; le format est établi sur le
  1.06, et la carte ne lit pas la version de l'objectif.
- **Son client** : `5_App/tool_station/tool_station.py`, qui lit la configuration, demande une
  confirmation, écrit, et relit.
- **Ce qu'un driver côté boîtier devrait refuser**, d'après la carte : `0x14`, `0x15`, `0x16` (sur le
  V-AF 24), `'X'` `0x34` quelles que soient ses données, et toute opération de service d'usine non
  listée ; et, puisque des cases inconnues ne valent pas « aucune », toute sous-commande `0x40` dont
  l'innocuité n'a pas été montrée sur le modèle en question.

---

## 8. Comment chaque modèle s'écarte

### 8.1 De l'AF 135

**Analyse statique, non observé.** Les différences ci-dessous sont des raisons de garder une portée par modèle et par version, pas des affirmations de compatibilité supplémentaires.

| Modèle ou groupe | Différence qui compte pour un boîtier |
|---|---|
| AF 14, génération STM32 (14 A) | La réception est disponible plus tôt dans la poignée de main ; le comportement des réponses et des erreurs du homing diffère, et les temps de l'AF 135 ne peuvent pas être recopiés. |
| AF 14, génération PIC32 (14 P) | Certains chemins de homing en échec envoient une erreur sans `10 00`. |
| V-AF 24 | Le nom peut dépendre d'un accessoire ; les préréglages natifs et l'effet persistant du `0x16`, dépendant du boîtier, diffèrent. |
| AF 35–150 | Limites et focus dépendants du zoom ; tourner la bague de zoom peut bouger le focus de façon autonome. La condition MF est liée à un commutateur physique. |
| AF 16 | Les notifications du fût et les fonctions de préréglage disponibles diffèrent. |
| AF 24 / 24 A | Générations de matériel et de firmware différentes ; le comportement du préréglage natif n'est pas la marque de Basilisk. |
| AF 75 | Pas de bouton sur le fût ; le mode service ne change pas la position de repos dans l'image étudiée. |
| AF 85 II | La fin d'un focus de service peut n'avoir aucune échéance ; un chemin d'échec du homing peut répondre alors que le moteur bouge encore. |
| AF 35 P | Ni bouton ni commutateur physique dans la configuration étudiée. |
| AF 14–24 | Une requête de version peut entrer en mode service ; le focus peut suivre le zoom et bouger après une réponse de homing. |

Ne pas déduire un comportement moteur identique d'un format de fil identique. Les bits 4–7 du `0x1D` n'ont pas été entièrement lus sur l'AF 35 P et l'AF 35–150. Les temps internes par modèle, les constantes de calibration, les décomptes de similarité des firmwares et les interfaces d'usine sont omis.

### 8.2 De `protocol.md`

Analyse statique, non observé, sauf là où la section citée dans la colonne de droite cite une capture.

| Sujet | Vue commune (`protocol.md`) | Samyang |
|---|---|---|
| quand les messages d'init sont servis | Samyang : à tout moment (§ 6.1) | confirmé, tout type connu dans tout état (§ 2.1) |
| trame erronée | abandonnée en silence (§ 3.2) | pareil ; jamais un `0x02` (§ 2.6) |
| un type inconnu | bloque (§ 4) | bloque jusqu'à la coupure d'alimentation ; type 0 non établi sur l'AF 135, pas un blocage sur le 14 A (§ 2.6, § 8.1) |
| VD | un mouvement ne démarre jamais sans VD (§ 1.3) | vrai sauf l'étape 4 du homing de l'iris (§ 2.4) |
| veille `0x16` | attend une ligne d'entrée basse pendant 50 ms (§ 7.15) | basse, 50 ms, basse à nouveau ; le 14 A sans les 50 ms (§ 2.2, § 8.1) |
| `0x1D` au-delà d'une limite déjà atteinte | pas de mouvement et un accusé (§ 7.4.2) | contesté entre les analyses (§ 4.3) |
| limites du `0x06` | 13873-30738 sur l'AF 135 (§ 7.6) | publiées ; l'objectif borne à 13723-30988 (§ 4.3) |
| `0x0D` | `0D 01` ; 50 ou 48 Hz sur l'AF 135 (§ 7.13) | offset 0 bits 0-1 ; pas de 30 Hz ; la période de la VD n'est pas mesurée (§ 2.4) |
| vitesse du `0x1D` | — | d'après l'offset 12 du `0x03` et le profil de boîtier (§ 4.2) |

---

## 9. Notre carte avec un Samyang

Ce que fait le code de ce dépôt ; il fait bouger l'AF 135 au banc.

### 9.1 La session

- **Reconnaissance** par le nom ou par une liste fermée de LensType2 (§ 1.2), aux réponses `0x07` et
  `0x3F` de l'init (`init.c`, `init_recognize()`).
- **Ordre de l'init** `01 07 3F 08 0B 09 0D 10 0A` (`protocol.md` § 6.1) ; `08 06` + 7 zéros à un
  Samyang (§ 5.3) ; **la boucle `0x03`/`0x04` démarre avec le `0x10`** pour un Samyang reconnu
  (§ 3.1) ; le `0x0A` et le `0x10` ne sont jamais renvoyés dans une session (`init.c`, `idempotent()`).
- **Un homing à elle**, `0x1C`, 100 ms, puis `10 08` (focus seul), quand l'init n'a pas fini
  (`4_Firmware/components/session/session.c`, `to_homing()`, `HOME10`).
- **Déplacements** : `1D lo hi 00 00`, absolu, en pas, sans attente, sans côté d'arrivée, dans les
  limites publiées resserrées de 5 pas (`drive.c`, `drive_goto()` ; `lens_rx.c`, `LIMIT_MARGIN`) ; le
  bit 4 de l'offset 12 du `0x03` mis pendant 30 paires après chaque `0x1D` (`drive.c`, `AF_OFF`,
  `AF_BIT`, `AF_FRAMES`) ; un arrêt est un `0x1C` seul en classe 1, renvoyé toutes les 1,5 s, trois
  envois au plus, jusqu'à un `1C` de n'importe quelle valeur ou un objectif immobile (`motion.c`,
  `STOP_MS`).
- **Rôle de la bague** d'après le bit 1 de l'offset 62 (§ 5.4) ; l'ouverture publiée des offsets 17-19
  recopiée dans le `0x03` (§ 5.5) ; le bouton d'après le bit 3 de l'offset 64 (`mark.c`, `BTN_BIT`).
- **Le `0x40`** : seulement `CUSTOM`, vers l'AF 135 (§ 6.6).
- **Une ré-init sans coupure d'alimentation** (perte du lien, réinitialisation douce) fait perdre à
  l'AF 135 sa configuration du commutateur jusqu'à ce qu'on le débranche (§ 5.2) ; une reprise ne
  coupe jamais les rails de la carte, par décision de l'auteur du 2026-10-23 (`session.c`, `on_due()`,
  `S_REC_WAIT` : l'attente, puis un nouveau départ).

### 9.2 Le faux AF 135

La suite fait jouer la carte contre un faux AF 135 (`4_Firmware/sim/lens135.c`), dont les réponses
sont des gabarits d'octets copiés des traces (`4_Firmware/sim/sources135.c`) et dont les mécanismes
suivent les § 2 à § 5. Ses simplifications déclarées (en-tête, S1 à S15) comprennent : le `0x1D` en
unité 0 seulement, sans la compensation des bits 6-7 (S6) ; seulement les accusés `1D` et `1C`
(S11) ; pas de mode astro, pas de limiteur, pas de `'W'` du commutateur (S7) ; l'iris comme un moteur
abstrait (S4). Ses limites sont celles que publie son `0x06` tracé, 13873 et 30738, et sa position de
repos après un homing est 16384, ou 14623 en mode service (`POS_REST`, `POS_THRESH_LO`).

### 9.3 Points contestés qui concernent un Samyang

Signalés, non corrigés ; la liste complète est `protocol.md` § 11.

- **Mouvement lu à l'offset 60 du `0x05`** (`lens_rx.c`, `move` ; `motion.c` ; `still.c`) : sur
  l'AF 135, l'offset 60 est un drapeau de la bague, ou la direction d'un déplacement en focus by wire
  (§ 5.4), et ni un `0x1D` ni un déplacement `'F'` `FB` ne le met (analyse statique, non observé) ;
  l'AF 135 met le bit 6 de l'offset 22 pendant que son focus bouge (§ 4.8).
- **Arrivée testée sur les offsets 2-3 du `0x06`** : sur l'AF 135, c'est sa position ; les offsets
  20-21 ont une trame de retard dans la capture du § 4.8.
- **L'annexe du `0x06` parcourue deux octets à la fois** : sans danger avec un Samyang tant que la
  carte n'envoie ni `0x22`, ni `0x2E`, ni `0x3C` ; un Samyang ajoute au plus trois accusés (§ 4.4).

---

## 10. Ce pour quoi `protocol.md` renvoie ici

| Sujet de la référence commune | Section Samyang |
|---|---|
| Enveloppe de service et commandes bornées | § 6.1–6.3 |
| Homing alors que le flux est déjà actif | § 3.1 |
| Effets de bord du `0x0A` | § 2.3 |
| Cadencement du flux et choix de la fréquence de trame | § 2.4 |
| Unités, arrivée et accusé du `0x1D` | § 4.2–4.4 |
| Profils de boîtier et comportement de la bague | § 5.2–5.5 |
| Effets persistants et portée de la liste blanche | § 7 |

Les renvois se font par section plutôt que par numéro de ligne, parce que les révisions de rédaction déplacent la prose. Les citations de captures gardent leurs numéros de ligne d'origine.

## 11. Ce qui reste inconnu

- Tout ce qui passe sur un fil pour les onze modèles autres que l'AF 135 ; leurs délais.
- Sur l'AF 135 : quels contacts de la monture sont les lignes supplémentaires de la poignée de main et
  de la veille ; le sens des bits 3-4 de l'offset 0 du `0x06` et de l'attente du bit 3 du `0x1D` ; la
  durée de l'attente par octet en mode service ; l'effet du type 0 et des types à partir de `0x4D` ;
  comment un `0x1D` reçu pendant un homing interagit avec la référence ; la cause du « `0x01` sans
  réponse » capturé (§ 2.7) ; quelle position de repos prend le 1.05 après un homing (§ 3.2) ; ce qui
  se passe quand une cible au-delà d'une limite est donnée à cette limite (§ 4.3) ; le sens des
  offsets 96-107 du `0x05` et de l'offset 1 du `0x08`.
- Ce que le firmware 1.05 de l'objectif du banc fait autrement que le 1.06 qui a été lu.
- Les cases marquées inconnues au § 7.2, et ce que les chargeurs d'amorçage font d'un drapeau de mise
  à jour.
- Le lien entre les consoles série des objectifs et les contacts de la monture.
- Sur le 14 A : ce que fait une réponse envoyée pendant la poignée de main ; l'effet d'un `0x0A` qui
  laisse tourner le minuteur des créneaux ; si un chien de garde matériel est armé.
- Le calcul de la cible du `0x1D` des modèles autres que l'AF 135 ; les bits 4-5 et 6-7 du 35 P et du
  35-150 ; la cible spéciale en unité 3 du 14 P, du 14 A, du 24, du 24 A et du 75.
- Le sens des pas croissants du 75 ; l'angle d'un front de la bague sur l'AF 135.
- Si c'est le 24 ou le 24 A que Samyang vend comme « astro » : le firmware ne le dit pas.
