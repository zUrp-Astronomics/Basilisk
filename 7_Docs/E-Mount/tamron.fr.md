# Objectifs Tamron en monture E — ce que voit le boîtier

[English](tamron.md)

## 0. Ce qu'est ce document

C'est le supplément Tamron au [protocole commun](protocol.fr.md) : identité, admission init/flux, réponses, comportement du focus et limites connues pour les sept images listées ci-dessous. Il suit les conventions communes d'offset et de longueur.

**Tout le comportement des objectifs Tamron décrit ici vient d'une analyse statique, pas d'une capture matérielle du projet.** Le simulateur du F051 est un modèle construit à partir de cette analyse. Il n'apporte aucune preuve indépendante sur l'objectif physique. Les constats détaillés sur le F051 ne sont pas d'office des constats sur les six autres modèles.

Les champs d'interface décodés, les tailles, les masques et l'attribution par modèle et par version sont conservés. Les images de firmware, les blocs binaires opaques, les données de calibration, les tables de continuation internes et les procédures de réglage usine ne sont pas publiés. Voir la [provenance](provenance.fr.md). Les cases inconnues et les chemins non suivis restent inconnus, y compris les effets sur l'EEPROM (§ 6).

## 1. Les sept modèles

### 1.1 Identité

Analyse statique, non observé, sauf les noms des LensType2 (ExifTool).

| Code du modèle | LensType2, `0x07` offsets 9-10 | Nom `0x3F` (offsets 1-64) | Nom ExifTool pour le LensType2 | Firmware |
|---|---|---|---|---|
| F051 | `0xC134` = 49460 | `E 24mm F2.8 F051` | Tamron 24mm F2.8 Di III OSD | 3.01 |
| F050 | `0xC135` = 49461 | `E 20mm F2.8 F050` | Tamron 20mm F2.8 Di III OSD | 3.01 |
| A036 | `0xC131` = 49457 | aucun : `0x3F` refusé (§ 7.1) | Tamron 28-75mm F2.8 Di III RXD | 3.00 |
| A046 | `0xC132` = 49458 | aucun : `0x3F` refusé (§ 7.1) | Tamron 17-28mm F2.8 Di III RXD | 3.00 |
| A056 | `0xC136` = 49462 | `E 70-180mm F2.8 A056` | Tamron 70-180mm F2.8 Di III VXD | 3.01 |
| A071 | `0xC137` = 49463 | `E 28-200mm F2.8-5.6 A071` | Tamron 28-200mm F2.8-5.6 Di III RXD | 4.01 |
| A057 | `0xC13A` = 49466 | `E 150-500mm F5-6.7 A057` | Tamron 150-500mm F5-6.7 Di III VC VXD | 4.01 |

La version du firmware nomme aussi la génération utilisée ci-dessous : v3.00 (A036, A046), v3.01
(F051, F050, A056), v4.01 (A071, A057).

- **Le code du modèle et la version du firmware** viennent du conteneur de mise à jour que Tamron
  publie pour chaque objectif : son champ de modèle est `0xA0` suivi du LensType2, octet de poids fort
  en premier (`0xA0C134` pour le F051), et son champ de version est la version donnée ici (analyse
  statique, non observé).
- **ExifTool** nomme les mêmes codes LensType2 (`https://exiftool.org`, `Sony.pm`, `%sonyLensTypes2` ;
  la copie générée dans ce dépôt : `4_Firmware/components/host/lens_names.c`, table `T`, codes 49457
  à 49466 ; noms raccourcis ici).
- **Les noms `0x3F`** sont des chaînes des images. Le gestionnaire qui en rend un n'est lu que sur le
  F051 (§ 2.2) ; sur le F050, l'A056, l'A071 et l'A057, le gestionnaire existe, il est atteignable
  (§ 5.1), et la chaîne est la seule de cette forme dans l'image (analyse statique, non observé).
- **La marque.** Aucune réponse d'un message standard ne porte le mot « Tamron » ; le nom `0x3F` non
  plus (analyse statique, non observé). L'octet de poids fort `0xC1` du LensType2 est partagé : la
  table ExifTool donne des codes `0xC1xx` qui peuvent aussi être des objectifs Tokina ou Viltrox
  (`lens_names.c`, codes 49473 et 49474). **Reconnaître un Tamron par son LensType2 exact**, dans une
  liste fermée.
- Les offsets 1-2 du `0x07` sont ceux du Samyang AF 135 sur cinq modèles (`protocol.md` § 7.7) : ils
  n'identifient aucun fabricant.

### 1.2 Les champs décodés des réponses constantes

Analyse statique, non observé. Là où le code de ce dépôt utilise un champ, il est cité.

**Réponse `0x01`** (33 octets). Le bitmap des offsets 0-7 (règle de `protocol.md` § 7.1) liste :

| Modèles | Types listés |
|---|---|
| F051, F050, A056, A071, A057 | 01-0D, 10, 14, 15, 16, 17, 19, 1B, 1C, 1D, 1F, 22, 28, 2E, 2F, 34, 35, 3A, 3B, 3C, 3D, 3F |
| A036, A046 | les mêmes sans `3C` ni `3F` |

- Offsets 8-31 : non publiés (extraits du firmware, sens inconnu).
- La liste n'est pas l'ensemble des types que l'objectif sert : les sept servent `0x26` et `0x3E` sans
  les lister ; les modèles v3.00 servent `0x3C` sans le lister ; `0x02`, `0x05`, `0x06` et `0x17` sont
  des types que l'objectif envoie, pas qu'il reçoit (§ 2.2).
- Le F051 garde la requête (analyse statique, non observé) ; ce qu'il y lit n'est pas établi.

**Réponse `0x07`** (35 octets) :

| Offset | Champ | F051, F050, A056 | A071 | A057 | A036, A046 |
|---|---|---|---|---|---|
| 0 | `01`, un objectif natif (`protocol.md` § 7.7) | `01` | `01` | `01` | `01` |
| 1, bit 1 | l'objectif peut passer à 1,5 Mbaud (§ 5.3) | mis | mis | mis | à zéro |
| 1, autres bits ; 2 ; 3-4 ; 7 | non publiés (extraits du firmware, sens inconnu), sauf les offsets 1-2 sur le F051, ci-dessous | | | l'octet de l'offset 2 diffère des six autres | |
| 5-6 | version du firmware, u16 little-endian, `0x0301` = 3.01 | 3.01 | 4.01 | 4.01 | 3.00 |
| 8 | `0xA0`, le premier octet du champ de modèle du conteneur (`protocol.md` § 7.7 : `A0` sur tout appareil que weiziqian a mesuré) | `A0` | `A0` | `A0` | `A0` |
| 9-10 | LensType2 (§ 1.1) | | | | |
| 11-14, 19-33 | non publiés (extraits du firmware, sens inconnu) | | | | |
| 15-18 | la constante commune à tout objectif de `protocol.md` § 7.7 | | | | |

- **Les offsets 5-6 sont la version du firmware, lue en little-endian** : `0x0301`, `0x0300`,
  `0x0401` égalent les versions du conteneur sur les sept. Le Samyang AF 135 met sa version dans
  l'autre sens (`01 05` = 1.05, `protocol.md` § 7.7).
- Le F051 marque un drapeau interne à chaque `0x07` ; ce drapeau est aussi mis par d'autres chemins,
  et ses lecteurs ne sont pas établis (analyse statique, non observé).
- **Sur le F051, les offsets 1-2 valent `03 70`**, les octets du Samyang AF 135 (`protocol.md` § 7.7 ;
  § 1.1). Le faux les renvoie (`lens_std.c`, `R07`).
- Notre carte lit les offsets 0-1 et 9-10 (`4_Firmware/components/session/lens_rx.c`, `lens_rx_id()`).

**Réponse `0x08`** (202 octets). F051, lue dans son gestionnaire :

| Offset | Champ |
|---|---|
| 0-1 | ouverture la plus grande, code d'ouverture (`protocol.md` § 8.1) : `0x1312` = f/2.9 |
| 2-3 | ouverture la plus fermée : `0x1900` = f/22.6 |
| 12, bit 2 ; 13, bit 0 | forcés à 0 par le gestionnaire, sens inconnu |
| 27-30 | une valeur de 32 bits que l'objectif calcule à chaque requête à partir de huit chiffres ASCII gardés dans sa propre mémoire ; le faux F051 la prend pour le numéro de série de l'unité et en fait un paramètre (`4_Firmware/sim/lens_std.h`, `lstd_params_t`, `serial`, marqué non établi) |
| 85, bit 7 | une copie du bit 7 de l'offset 0 de la requête (`4_Firmware/sim/lens_std.c`, `handle()`, cas `0x08`) |
| tout autre octet | non publié (extrait du firmware, sens inconnu) |

- Notre carte prend les offsets 0-3 comme plage d'ouverture (`protocol.md` § 7.8 ; `lens_rx.c`,
  `ap_min`, `ap_max`). Le faux F051 répond f/2.9 à f/22.6 (`lens_std.c`, `R08`).
- **Les autres modèles.** Chaque image contient un bloc de 202 octets de même forme. Ses offsets 0-3
  valent : F050, A036, A046 et A056 f/2.9 à f/22.6, A057 f/5.0 à f/22.6, A071 f/2.9 à f/15.7. Sur les
  zooms, la plage change avec la focale, et il n'est pas établi que leur gestionnaire réécrive ces
  offsets à l'exécution (analyse statique, non observé).
- **La requête.** Le F051 la garde, en effaçant deux bits de son offset 1 dans sa copie ; il lit
  **le bit 7 de l'offset 0** (§ 2.7). Aucune lecture des autres bits de l'offset 0 n'a été trouvée
  (analyse statique, non observé). Notre carte envoie `08` et huit zéros à un Tamron
  (`4_Firmware/components/session/init.c`, `body08_flags()`).

**Réponse `0x09`** (12 octets). F051 : un bloc constant, sauf le bit 1 de l'offset 1, qui porte une
entrée que le F051 lit par une fonction qui répond toujours 0 : probablement une commande du fût que
cet objectif n'a pas. Tous les autres bits des offsets 0-10 : non publiés (extraits du firmware, sens
inconnu) (analyse statique, non observé). Le faux répond `09` et onze zéros (`lens_std.c`,
`handle()`).

**Réponse `0x0A`** (17 octets) : la requête combinée par ET avec le masque de capacités de l'objectif,
dont les champs sont : offsets 0-2, les 18 blocs du `0x05` (bits 0-17 mis, bits 18-23 à zéro) ;
offset 8, les 8 blocs du `0x06` (tous mis) ; tout autre offset nul (`protocol.md` § 7.10 ;
`lens_std.c`, `MASK0A`). Pour la requête `FF 7F … 3F`, la réponse est la requête. Lu sur le F051 ; les
six autres ont la même structure de gestionnaire (analyse statique, non observé).

**Réponse `0x0B`** (3 octets) : `0B`, l'offset 0 de la requête, `00` (`lens_std.c`, `handle()`). Le
F051 garde aussi le fait que cet offset 0 était non nul ; l'usage n'est pas établi (analyse statique,
non observé).

**Réponse `0x0D`** (2 octets) : `0D 00`, pas `0D 01` comme tout objectif Sony et Samyang de
`protocol.md` § 7.13 (`lens_std.c`, `handle()` ; analyse statique, non observé). Le F051 garde la
requête.

**Réponse `0x3D`** (64 octets, constante) : offsets 0-62 non publiés (extraits du firmware, sens
inconnu). Le F051 met un drapeau interne quand l'offset 0 de la requête est nul ; son usage n'est pas
établi (analyse statique, non observé).

**Réponse `0x3F`** (66 octets) : offset 0 **non écrit** : il contient ce que la transmission
précédente a laissé dans le tampon d'émission de l'objectif, et ne doit pas être lu ; offsets 1-64 : le
nom du § 1.1, complété par des zéros (`lens_std.c`, `handle()`, `NAME3F` ; analyse statique, non
observé). L'offset 0 de la requête n'est pas lu.

**Autres réponses de taille fixe** (F051 ; analyse statique, non observé) :

| Type | Réponse | Connu |
|---|---|---|
| `0x26` | 5 octets | seul l'octet de type est écrit ; les quatre autres sont ce que la transmission précédente a laissé dans le tampon d'émission |
| `0x28` | 36 octets | contenu non lu |
| `0x35` | 40 octets | contenu non lu ; effet de bord au § 5.5 |
| `0x3A` | 24 octets, classe 3 | Descripteur d'un transfert de bloc opaque ; les données internes et la taille de stockage ne sont pas publiées. |
| `0x3B` | 492 octets, classe 3 | le bloc de 488 octets suivant de cette zone ; contenu non interprété (non publié) |
| `0x3E` | 12 octets | contenu non lu |

---

## 2. La session du F051, vue de la monture

Lue sur le F051. Le § 7 dit ce qui vaut sur les six autres : les gardes et les deux variables d'état
sont identiques sur les sept (analyse statique, non observé). Le faux F051 met en œuvre cette section
(`4_Firmware/sim/lens_std.c`, `guard()`, `handle()`, `dispatch()`, `continuation()`).

### 2.1 Deux variables d'état

**Analyse statique, non observé.**

Le boîtier doit distinguer la phase init de la phase flux et doit attendre les réponses en attente. La mise sous tension démarre en init, sans réponse en attente, sur les sept modèles étudiés. `0x0A` change de phase (§ 2.4). Le silence seul ne ramène pas l'objectif en init ; aucun délai de ce genre n'a été identifié. Les conditions d'admission ci-dessous décrivent l'interface, sans reproduire le stockage interne de l'état de l'objectif.

### 2.2 Les gardes

Identiques, type par type, sur les sept modèles (analyse statique, non observé ; F051 :
`lens_std.c`, `guard()`) :

| Garde | Types |
|---|---|
| **init** : phase init **et** état de réponse libre | `01 07 08 09 0B 0C 0D 10 14 15 16 19 1B 26 28 34 3D 3E`, et `3F` sur le F051, le F050, l'A056, l'A071, l'A057 |
| **libre** : état de réponse libre, toute phase | `0A 35` |
| **flux** : phase flux | `03 1C 1D 1F 22 2E 2F 3C` |
| **aucune** | `04 3A 3B` |
| **toujours refusés** : le gestionnaire ne répond rien et ne consomme rien | `00 02 05 06 0E 0F 11 12 13 17 18 1A 1E 20 21 23 24 25 27 29 2A 2B 2C 2D 30 31 32 33 36 37 38 39` |
| **refusés avant tout gestionnaire** | tout type ≥ `0x40` (F051, F050, A056, A071, A057) ; tout type ≥ `0x3F` (A036, A046) |

- Un message dont la garde échoue est refusé par un `0x02` de code 4 (§ 2.3), et rien d'autre ne se
  passe.
- **Tailles consommées** : chaque gestionnaire consomme la taille de `protocol.md` § 4.1, la même que
  le Samyang AF 135 pour tout type que les deux servent (`lens_std.c`, `consumed()`). Aucun
  gestionnaire ne lit la longueur de la trame : un message de mauvaise taille décale le pavage, et les
  octets suivants sont lus comme des types jusqu'à ce que l'un soit refusé (analyse statique, non
  observé).
- Les gestionnaires envoient leur réponse immédiate depuis le traitement de la trame, en classe 2
  (analyse statique, non observé ; `lens_std.c`, `reply()`).
- **Les sous-messages qui précèdent un message refusé ont été exécutés** (§ 2.3).

### 2.3 Le refus `0x02`

`02 <classe> <type> <code> 00 00 00 00`, 8 octets, **classe 3, séquence 0** (`protocol.md` § 7.2 ;
`lens_std.c`, `send_err()`, `dispatch()` ; analyse statique, non observé) :

| Code | Cause, vérifiée dans cet ordre | Champ de classe | Champ de type | Exécuté avant |
|---|---|---|---|---|
| 1 | dernier octet différent de `55` | `FF` | `FF` | rien |
| 2 | premier octet différent de `F0` | `FF` | `FF` | rien |
| 3 | somme de contrôle fausse | `FF` | `FF` | rien |
| 4 | un message de type 0 ou à partir de la borne de répartition (§ 2.2), ou un gestionnaire qui refuse | la classe reçue | le type du **premier** message de la trame ; `FF` si le refusé est le premier | chaque message avant le refusé |

- **Un seul `0x02` par trame** : le parcours s'arrête au premier refus.
- **Un `0x02` ne nomme le message refusé que s'il est seul ou premier.** Un boîtier qui veut savoir
  quel message a été refusé l'envoie seul.
- **Chaque `0x02` remet l'état de réponse à libre.** Une réponse différée alors en attente est
  **perdue** (la réponse du `0x1B`, la fin d'un homing, un `0x0C` en cours) (`lens_std.c`,
  `send_err()` ; analyse statique, non observé). C'est aussi la seule issue que le code offre pour
  sortir d'un état *waiting* ou *ready* coincé : n'importe quelle trame refusée. L'A036 ne fait ni
  l'un ni l'autre (§ 7.1).
- **Ce qu'un refus dit au boîtier** : à un message d'init, l'objectif n'est pas en init ou une réponse
  est en attente ; à un message de flux, l'objectif n'est pas en flux (analyse statique, non observé).

`protocol.md` § 4 et § 6.1 renvoient ici.

### 2.4 Le `0x0A` : la bascule de phase

- Accepté quand l'état de réponse est libre, dans **l'une ou l'autre** phase. En init, il fait passer
  l'objectif en flux. En flux, il le ramène en init et **arrête le flux** (analyse statique, non
  observé ; `lens_std.c`, `handle()`, cas `0x0A`).
- **La disposition des blocs du `0x05` et du `0x06` est fixée par le premier `0x0A` que l'objectif
  reçoit après son démarrage, et jamais recalculée** : un `0x0A` ultérieur reçoit une réponse qui
  annonce les blocs qu'il demande combinés par ET avec le masque de capacités, tandis que le flux garde
  les blocs accordés la première fois (`lens_std.c`, `layout()` : il ne dispose que tant que l'octet de
  type du tampon de flux est encore nul ; analyse statique, non observé). Le seul chemin trouvé qui
  dispose à nouveau les blocs est une réinitialisation de la session qui peut suivre un `0x16`
  (§ 5.6).
- **La réponse** est celle du § 1.2. Elle part en classe 2, comme réponse immédiate.
- **Un `0x0A` n'annule pas un ordre de focus** (§ 4.4) : revenu en init, l'ordre peut continuer, et son
  accusé n'a aucune trame où partir (analyse statique, non observé).
- **Un `0x0A` pendant un homing** est accepté : le flux démarre avant la fin du homing (§ 3).
- **Conséquence pour un boîtier** : un second `0x0A` remet l'objectif en init alors que le boîtier le
  croit en flux ; tout `0x03` ultérieur est refusé (`protocol.md` § 6.1, § 7.10 ; `init.c`,
  commentaire de `idempotent()`). Notre carte l'envoie une fois par session, et une fois de plus
  seulement comme « réinitialisation douce » d'un objectif qui ne répond pas à son `0x01` (§ 8).

`protocol.md` § 7.10 renvoie ici.

### 2.5 Le flux

**Analyse statique, non observé.**

Le F051 n'émet `0x05` et `0x06` qu'en phase flux. Contrairement à l'AF 135, la poursuite du flux n'exige pas une nouvelle paire `0x03`/`0x04`. La source de cadencement physique n'a pas été établie sur le matériel : la simulation utilise la VD par défaut et expose une période interne facultative. Fournir le cadencement normal du boîtier ; ne pas en déduire qu'une session sans horloge est prise en charge.

Le premier `0x0A` choisit la disposition du flux. Les masques `FF 7F … 3F` donnent 97 et 40 octets, type compris. Les accusés suivent le `0x06` ; plusieurs fins d'une même sorte avant une trame émise peuvent être fusionnées. Un boîtier doit analyser la charge complète plutôt que de supposer un seul message de taille fixe.

| Message et offsets | Interprétation visible du boîtier, d'après l'analyse |
|---|---|
| `0x05`, 17–19 | Pas de valeur de bague d'ouverture publiée sur le F051 |
| `0x05`, 20–21 | Position du focus en unités de distance Sony |
| `0x05`, 22 | Bit 6 : focus en mouvement ; bit 7 : module de focus actif |
| `0x05`, 24–27 | Valeurs liées à la focale ; les valeurs exactes du F051, une focale fixe, ne sont pas établies |
| `0x06`, 0 | Bits 0–2 : inactif / actif / référencé ; bits 3–6 : limite logicielle haute, logicielle basse, matérielle haute, matérielle basse |
| `0x06`, 1 | Bit 1 : mouvement vers les positions plus hautes ; bit 2 : vers les plus basses |
| `0x06`, 2–3 | Position commandée retardée, pas une mesure mécanique directe |
| `0x06`, 7–10 | Limites logicielles basse et haute publiées |
| `0x06`, 20–21 et 32–38 | Choisis par la requête `0x08` ; la sémantique exacte du sélecteur reste non résolue (§ 2.7) |

Les positions croissent vers la mise au point rapprochée. Les hypothèses propres au modèle et ses différences sont au § 9 ; sa sortie ne transforme pas ces constats statiques en captures.

### 2.6 Les réponses différées

Six réponses partent après le retour du gestionnaire, depuis une tâche de fond de l'objectif (analyse
statique, non observé ; `lens_std.c`, `continuation()`, `homing_task()`) :

| Réponse | Mise prête par | Classe |
|---|---|---|
| `0C xx` | le gestionnaire du `0x0C` ; puis le changement de vitesse se déroule sur plusieurs tours (§ 5.3) | 2 |
| `10 00` / `10 01` | la fin de la tâche de homing (§ 3) | 2 |
| `19 00` | le gestionnaire du `0x19` (§ 5.4) | 2 |
| `1B` + 10 octets | une condition sur le module d'iris après un `0x1B` (§ 5.4) | 2 |
| `34` + 23 octets | le gestionnaire du `0x34` (§ 4.7) | 2 |
| `17 xx yy` | un événement interne dont la source n'a pas été lue | 3 |

- **Quand.** Au premier tour de cette tâche de fond après que la réponse est prête ; cela ne dépend ni
  d'une trame ni d'un minuteur. Le délai en temps dépend des autres tâches de l'objectif et n'est pas
  lisible (analyse statique, non observé). Le faux en fait un paramètre (`lens_std.h`, `defer_us`).
- **Tant qu'une réponse est en attente** (état de réponse *waiting* ou *ready*), chaque message d'init
  et le `0x0A` sont refusés par un `0x02` — et ce `0x02` fait perdre la réponse en attente (§ 2.3).
  `0x04`, `0x3A` et `0x3B` passent toujours, et les messages de flux aussi tant que l'objectif est en
  flux ; le `0x35` est refusé. **Un boîtier attend la réponse différée avant d'envoyer quoi que ce soit
  qui exige l'état libre.**
- **La fin d'un homing écrase** la réponse qui était en attente, quelle qu'elle soit : sa réponse prend
  la place d'une réponse `0x1B` ou `0x19` en attente (analyse statique, non observé).
- Les entrées de table qui exécutent ces réponses sont les entrées « `0x40` + n » du § 5.1.

`protocol.md` § 13 renvoie ici.

### 2.7 Le bit 7 de la requête `0x08`

Analyse statique, non observé. Le F051 garde la requête `0x08` ; le bit 7 de son offset 0 :

- est copié dans le bit 7 de l'offset 85 de sa réponse `0x08` (§ 1.2 ; `lens_std.c`, `handle()`) ;
- choisit, à chaque trame de flux, laquelle de deux grandeurs internes du module de focus l'objectif
  publie aux offsets 20-21 du `0x06`, et lequel de deux jeux de sept valeurs il publie aux offsets
  32-38 du `0x06`. Les analyses lisent 20-21 comme la position du codeur, et `protocol.md` § 7.6 donne
  32-38 comme des échantillons de vitesse du focus (weiziqian) ; quelle grandeur et quel jeu chaque
  valeur du bit choisit n'est pas établi.
- Le NEX-7 envoie le bit 7 mis (`C0`), notre carte à zéro (`protocol.md` § 7.8). Le faux ne publie pas
  les offsets 20-38 du `0x06` (§ 9).

`protocol.md` § 7.8 renvoie ici.

### 2.8 La couche physique, telle que le faux la modélise

**Analyse statique, non observé.** Le faux objectif n'est pas une mesure de la couche physique.

Le modèle reçoit tant que BODY_CS est haut et émet avec la poignée de main CS objectif/boîtier. Il observe des intervalles de repos minimaux avant d'émettre : 500 µs sur LENS_CS et 50 µs sur BODY_CS, plus un délai de retournement configurable. Le rapport entre le cadencement des trames de l'objectif réel et la VD n'est pas résolu (§ 2.5).

Ces temps sont des entrées de simulation tirées de l'analyse. Les affectations réelles des broches, les transitions des lignes et les tolérances de temps demandent encore une capture avant de pouvoir être énoncées comme des valeurs mesurées. Les dispositions des tampons, la mise en œuvre des interruptions et le nombre d'instructions des attentes actives ne font pas partie de cette référence côté boîtier.

## 3. Homing : `0x10`

**Analyse statique du F051, non observé.**

`0x10` n'est accepté qu'en init, sans réponse en attente. Sa fin est différée. `10 00` indique le chemin réussi, `10 01` un chemin d'échec ; aucune durée observée n'est disponible. Le délai de homing simulé est un paramètre du modèle, pas une mesure.

Un `0x0A` peut démarrer le flux avant la fin du homing. Une autre requête qui exige un état de réponse libre peut provoquer un refus et la perte de la réponse de homing en attente (§ 2.3, § 2.6). Attendre la fin avant de poursuivre l'init normale. Ne pas déduire le comportement détaillé du F051 pour les six autres modèles du seul fait qu'ils exposent un gestionnaire `0x10`.

L'algorithme de référencement interne de l'objectif, ses constantes de calibration et l'enchaînement de ses moteurs sont hors du contrat côté boîtier.

## 4. Déplacements du focus

Lu sur le F051 seulement (§ 7.2). Analyse statique, non observé, sauf là où le code est cité. Le
faux F051 modélise le `0x1D` en pas seulement, et le `0x1C` (`lens_std.c`, en-tête, simplification
S6 ; `pickup()`, `finish_check()`, `post_acks()`).

### 4.1 Une seule tâche de focus

**Analyse statique du F051, non observé.**

Un nouvel ordre de focus remplace en général le précédent ; la fin de l'ordre remplacé peut ne jamais être rapportée (§ 4.4). `0x3C` fait exception et a son propre comportement d'accusé. Le mouvement peut finir sur une cible ou sur une limite, et `0x1C` demande un arrêt.

Une requête `0x1D` ne fournit pas de vitesse moteur. Aucune durée physique du tick moteur n'est établie par une capture, si bien qu'une constante de vitesse interne extraite ne donnerait pas à un contrôleur une échéance de mouvement fiable. Utiliser l'accusé et les observations d'état externes, avec un délai d'attente propre au contrôleur.

### 4.2 `0x1D` : unités refusées, et les constantes des bits 6-7

Les drapeaux de l'offset 3 ont la disposition de `protocol.md` § 7.4.2. Sur le F051 :

| Bits 0-1, unité | Absolu (bit 2 = 0) | Relatif (bit 2 = 1) |
|---|---|---|
| 0 | pas moteur | pas moteur |
| 1 | **refusée** | **refusée** |
| 2 | **refusée** | des multiples d'une unité que l'objectif calcule à partir d'une valeur que fournit le boîtier ; laquelle n'est pas établi |
| 3 | unité de distance Sony (`protocol.md` § 8.3), convertie comme par `0x2E` | **refusée** |

- **Une unité refusée** : la tâche finit sans mouvement et est accusée `1D 01` (`lens_std.c`,
  `pickup()`). Les objectifs Samyang ne refusent que l'unité 1, avec `1D 00` (`protocol.md` § 7.4.2).
- **Relatif** : les offsets 0-1 sont un déplacement signé sur 16 bits depuis la position courante ; le
  résultat est borné à 0-65535 avant que les bornes de cible ne s'appliquent. Un déplacement relatif
  de 0 donne la position courante, quelle que soit l'unité (`pickup()`).
- **Bits 6–7, côté d'arrivée** : sur une cible absolue, 2 choisit une approche par le bas et 1 par le haut ; 0 ou 3 choisit une approche directe. La distance de dépassement interne dépend du modèle et n'est pas une constante de calibration côté boîtier.

- **Bit 3, attente du cycle** : la tâche ne démarre qu'au tick moteur qui suit un tick où l'offset 11
  du `0x03` valait l'offset 10 moins un (un offset 10 à 0 compte pour 1), et sa fin n'est testée qu'à
  de tels ticks (`protocol.md` § 7.4.2). Avec le `0x03` de notre carte (offset 10 = 6, offset 11
  toujours à 0), une telle tâche ne démarre jamais ; notre carte ne met jamais le bit (`drive.c`,
  `drive_goto()`).
- **Bits 4-5 et offset 2, oscillation** : lus seulement quand le bit 3 est mis ; échelle 0 = l'octet
  brut, 2 = 1/32 de l'unité relative.
- Octets de drapeaux des drivers : `0x00` absolu en pas ; `0x03` absolu en distance Sony ; `0x04`
  relatif en pas ; `0x06` relatif dans l'unité de l'objectif ; plus `0x40` ou `0x80` pour un côté
  d'arrivée.

`protocol.md` § 7.4.2 et § 13 renvoient ici.

### 4.3 Bornes et arrêts

**Analyse statique, non observé.**

Une cible peut être bornée sans réponse d'erreur. Les limites logicielles basse et haute sont publiées aux offsets 7–10 du `0x06` ; lire ces valeurs plutôt que de recopier des constantes de calibration d'une image de firmware. Les valeurs numériques par défaut du simulateur sont des entrées du modèle, pas des limites mesurées d'un objectif physique.

Un ordre peut finir aussitôt sur une limite logicielle ; une condition de butée matérielle peut empêcher le mouvement dans l'un ou l'autre sens. Par conséquent, `1D 00` seul ne prouve pas l'arrivée à la cible demandée. Comparer la position publiée et les drapeaux de limite. Un `0x1D` suivant remplace la tâche précédente ; un arrêt séparé n'est pas nécessaire pour seulement effacer un arrêt sur limite terminé.

### 4.4 Accusés et éviction

Ajoutés après le `0x06` (§ 2.5) :

| Accusé | Quand |
|---|---|
| `1C 01` | un arrêt (`0x1C`) fini (`lens_std.c`, `post_acks()`) |
| `1C 03` | un arrêt qu'un `0x3C` a interrompu, fini plus tard |
| `1D 00` | un `0x1D` fini, décodé sans erreur (`post_acks()`) |
| `1D 01` | un `0x1D` avec une unité refusée (`post_acks()`) ; un `0x1D` interrompu par un `0x3C` |
| `1F 00`, `1F 01` | un `0x1F` fini ; ce qui décide entre les deux n'est pas établi |
| `22 vL vH`, `2E vL vH` | une conversion prête (§ 4.8) |
| `3C xx 00 00` | un `0x3C` fini, bits 0-1 de `xx` = la direction reçue |

| Un `0x1D` en cours, puis | Effet |
|---|---|
| un autre `0x1D` | écrasé ; un seul accusé, celui du dernier |
| `0x1C`, `0x1F`, `0x34`, une tâche interne | écrasé ; **l'ancien ne reçoit aucun accusé** |
| `0x3C` | sauvegardé ; il reçoit `1D 01` ; le `0x3C` s'exécute |
| `0x22`, `0x2E` | pas écrasé ; les deux accusés arrivent |
| `0x03` | rien sur le focus ; la cible de l'iris est mise à jour |
| `0x0A` | la phase passe en init et le flux s'arrête ; la tâche n'est pas annulée, et son accusé attend un flux (§ 2.4) |

- Le `0x34` n'a pas d'accusé dans le flux : sa réponse est sa réponse différée (§ 4.7).
- Une tâche interne (homing, calibration) n'est jamais accusée.
- **Un `0x1D` qui ne reçoit jamais d'accusé** : refusé hors du flux (un `0x02` à la place) ; écrasé
  par `0x1C`, `0x1F`, `0x34` ou une tâche interne ; bit 3 mis avec un cycle qui ne vient jamais ; un
  asservissement qui ne se stabilise jamais.

`protocol.md` § 7.4.1 et § 7.4.2 donnent ces valeurs en bref.

### 4.5 `0x1C`

En flux seulement. Il pose une tâche d'arrêt qui tient la position, efface l'accusé en attente d'un
`0x1D`, et est accusé `1C 01` (`lens_std.c`, `handle()`, `start_job()`, `post_acks()`). Notre carte
accepte toute valeur de `1C` comme la fin de son arrêt (`protocol.md` § 7.4.1).

### 4.6 `0x3C`

En flux seulement. Sa valeur signée aux offsets 1-2 choisit une direction par son signe et une vitesse
par sa grandeur ; la cible est l'une de deux limites internes du module de focus, choisie par le
signe. L'analyse de l'automate lit ces limites comme les limites logicielles ; les commentaires des
paramètres du faux lisent les deux mêmes grandeurs comme les butées matérielles moins un décalage
(`lens_std.h`, `hard_low`, `hard_high`). Non tranché ; le faux ne modélise pas `0x3C` (analyse
statique, non observé).

### 4.7 `0x34`

- **En init seulement** (§ 2.2) : refusé en flux.
- Une tâche de focus, avec les champs de `protocol.md` § 7.18 ; l'offset 4 est un temps en
  millisecondes sur lequel la réponse prévoit la position.
- La réponse est différée (§ 2.6) et part au tour suivant de la tâche de fond, **sans attendre la fin
  du déplacement** ; 20 de ses octets sont nuls ; l'offset 0 est un statut de la conversion d'unité
  dont le sens n'est pas établi (`protocol.md` § 7.18, § 12).
- Il évince un `0x1D` sans accusé. Il n'est pas établi que le déplacement se déroule pendant que le
  flux est arrêté.

### 4.8 `0x1F`, `0x22`, `0x2E`

- `0x1F` : en flux seulement ; une tâche de focus, découpée en les mêmes champs que sur le Samyang
  AF 135 ; ce que l'objectif fait de chaque champ n'est pas établi (`protocol.md` § 7.4.3, § 12).
- `0x22`, `0x2E` : en flux seulement ; conversions entre pas moteur et unité de distance Sony
  (`0x0700` = infini, décroissant vers la mise au point rapprochée) ; elles ne touchent pas la tâche de
  focus ; le résultat est ajouté à un `0x06` ultérieur (`protocol.md` § 7.4.4).

### 4.9 Le `0x03` et le `0x04`, tels que le F051 les lit

Analyse statique, non observé (`protocol.md` § 7.3, § 7.4 donnent la vue commune).

| Message, offset | Lu par le F051 |
|---|---|
| `0x03` 0-1, 10, 11, 16 (bits 0-3), 17 | gardés ; 10-11 servent le bit 3 du `0x1D` (§ 4.2) ; l'usage des autres n'est pas établi |
| `0x03` 2 | bits 4-6 passés à la commande de l'objectif ; usage non établi |
| `0x03` 3-4, 5-6, 7 bit 7 | la cible de l'iris : 3-4 si le bit 7 de l'offset 7 vaut 0, 5-6 s'il vaut 1 ; les deux nuls mettent un drapeau interne |
| `0x03` 7 bit 3 | passé au module d'iris ; usage non établi |
| `0x03` 12 bits 2-5 | gardés ; le bit 3 (ou les offsets 13-14 = 7 ou 9) met l'iris dans un mode d'entraînement, sinon dans l'autre ; le bit 4 choisit un réglage supplémentaire de l'iris |
| `0x03` 13-14 | une valeur testée contre 7 et 9 (le mode d'entraînement de l'iris, ci-dessus), et contre 3, 4, 10, `0x34`, `0x36` (un réglage supplémentaire de l'iris) |
| `0x04` | pas de garde ; sept champs gardés, dont le bit 1 de l'offset 3 : mis, la bague de mise au point manuelle est découplée (`protocol.md` § 7.4) |

Le faux ne modélise pas l'iris : il accepte le `0x03` sans effet (`lens_std.c`, en-tête,
simplification S5).

---

## 5. Messages et entrées de table propres à Tamron

### 5.1 Les entrées « `0x40` + n » : des créneaux de continuation, pas des messages

**Analyse statique, non observé.**

Les valeurs trouvées dans une table de répartition d'un firmware ne sont pas d'office des identifiants de message valides sur le fil. Dans les applications Tamron étudiées, les entrées étiquetées au-dessus de la borne de répartition du fil sont des continuations internes d'opérations différées ; envoyer ces indices comme messages est refusé. En particulier, les entrées de table `0x4C` et `0x5A` n'établissent pas de commandes de monture sur ces modèles Tamron.

Les signalements publics de `0x4C` sur un adaptateur TECHART et un objectif Yongnuo, et de `0x5A` sur TECHART, concernent d'autres appareils :

- [weiziqian, 0x4C](https://github.com/weiziqian/E-mount-protocol-RE/blob/main/docs/msg_0x4C.md)
- [weiziqian, 0x5A](https://github.com/weiziqian/E-mount-protocol-RE/blob/main/docs/msg_0x5A.md)

Cette analyse Tamron ne vérifie ni ne réfute ces observations. Elle ne donne aucune base pour sonder ces appareils avec des indices internes. L'A036 et l'A046 n'ont pas non plus la requête de nom `0x3F` ; les cinq autres modèles étudiés l'exposent.

### 5.2 Pas de canal de service sur la monture

**Analyse statique, non observé.** Aucune des sept applications étudiées n'expose l'enveloppe de service `0x40` de Samyang comme commande de monture. Les moyens privés de réglage usine ne font pas partie de l'interface boîtier prise en charge et ne sont pas documentés ici. Ne pas déduire un canal de service de la présence de chaînes d'usine dans une image.

### 5.3 `0x0C`

- Garde init. La réponse est différée : `0C xx`, bit 0 = vitesse acceptée, mis seulement si le bit 1 de
  l'offset 1 du propre `0x07` de l'objectif est mis (`protocol.md` § 5). Le changement de vitesse se
  déroule ensuite sur plusieurs tours, pendant lesquels l'état de réponse reste *ready* et chaque
  message d'init est refusé (analyse statique, non observé).
- Un refus pendant le changement fait perdre la réponse (§ 2.3), et le compteur d'étapes du changement
  n'est pas remis à zéro : le `0x0C` suivant reprendrait là où il s'est arrêté (analyse statique, non
  observé).
- L'A036 n'a pas de continuation pour `0x0C` (§ 5.1) : ce qu'il répond n'est pas établi. L'A046 en a
  une, et son `0x07` a le bit 1 à zéro (§ 1.2).
- Notre carte ne l'envoie jamais (`protocol.md` § 5).

### 5.4 `0x19` et `0x1B`

Analyse statique, non observé.

- **`0x19`** : garde init. Si le bit 0 de l'offset 0 de la requête est mis, il change en une autre
  valeur un mode interne que l'objectif dérive du `0x03` (§ 4.9) ; son sens n'est pas établi. Réponse
  `19 00`, différée (§ 2.6 ; `lens_std.c`, `continuation()`). weiziqian liste `0x19` comme mis en œuvre
  par un adaptateur TECHART, contenu inconnu
  (`https://github.com/weiziqian/E-mount-protocol-RE/blob/main/docs/msg_0x19.md`).
- **`0x1B`** : garde init ; il commande l'iris (`protocol.md` § 7.17). Il met l'état de réponse en
  *waiting* ; une condition sur le module d'iris rend ensuite la réponse prête. Il n'est pas établi si
  cette condition est la fin du mouvement de l'iris ou un délai. Pendant l'attente, les messages
  d'init et le `0x0A` sont refusés et font perdre la réponse (§ 2.6). L'offset 9 de la réponse ne
  garde que ses bits 0-2. Le faux remplace la condition par un délai et la réponse par des paramètres
  (`lens_std.h`, `iris_1b_us`, `r1b` ; `lens_std.c`, `continuation()` ; simplification S5).

### 5.5 `0x35`

Garde : état de réponse libre, toute phase. Il arrête les deux interruptions de minuteur qui mettent
le flux en file, **sans changer la phase** ; en flux, la routine de trame suivante peut les réarmer.
Réponse de 40 octets, contenu non lu (analyse statique, non observé). Le faux ne le modélise pas
(`lens_std.c`, `handle()`). weiziqian lit `0x35` comme un porteur de lignes optiques (`protocol.md`
§ 7.21).

### 5.6 `0x16`

**Analyse statique, non observé.** `0x16` est admis en init, refusé en flux, et répond `16 00` aussitôt. Cette réponse ne prouve pas que la mise hors tension, le parcage des moteurs ou une transition de fin de session est achevé.

Certains chemins de réinitialisation de session peuvent permettre une nouvelle disposition du flux au `0x0A` suivant ; les conditions ne sont pas entièrement établies. Que l'objectif se mette ensuite en veille, refasse une poignée de main ou reste joignable n'est pas résolu. Les six autres modèles ont la même règle d'admission, mais leurs chemins d'extinction détaillés n'ont pas été lus.

Basilisk n'envoie pas cette commande ; le faux F051 ne la met pas en œuvre. Les effets persistants sont traités au § 6.

### 5.7 `0x17`, `0x2F`, `0x14`, `0x15`

- **`0x17`** : `17 xx yy`, classe 3, envoyé par l'objectif sur un événement interne ; le code qui lève
  l'événement n'a pas été lu. En flux, tant qu'il est en attente, le `0x0A` et le `0x35` sont refusés
  (analyse statique, non observé). `protocol.md` § 7.16.
- **`0x2F`** : en flux seulement ; l'objectif garde ses deux octets et ne fait rien de visible
  (`protocol.md` § 7.4.6).
- **`0x14`** et **`0x15`** : § 6.

---

## 6. Écritures en mémoire non volatile

### 6.1 F051

**Analyse statique, non observé.**

Aucun chemin d'un message de monture vers la programmation de la flash n'a été identifié dans les chemins relus de l'application du F051. L'indirection d'accès à l'EEPROM n'a pas été entièrement suivie : l'absence d'écriture persistante par chaque message standard est une déduction, pas un fait établi.

Les requêtes `0x14` et `0x15`, liées à la mise à jour, sont hors de l'interface autorisée de Basilisk. `0x14` peut faire quitter l'application et arrêter les réponses normales jusqu'à la coupure de l'alimentation. Le comportement au-delà de cette transition n'est pas établi ici. L'interface de réglage usine et sa carte mémoire sont volontairement hors de cette référence.

### 6.2 Les sept

**Analyse statique, non observé.**

| Portée | Conclusion publique |
|---|---|
| F051 | Les chemins de flash relus n'établissent pas d'écriture par la monture ; la couverture de l'EEPROM est incomplète (§ 6.1). |
| F050, A036, A046, A056, A071, A057 | Les chemins d'écriture persistante n'ont pas été suivis de façon exhaustive ; inconnu ne veut pas dire « aucun ». |
| Les sept | Des gestionnaires liés à la mise à jour existent ; l'application contient des moyens de réglage hors de l'interface de monture ordinaire. Leur accessibilité depuis un montage physique réel n'a pas été mesurée. |

Basilisk n'envoie jamais `0x14`, `0x15` ou `0x16`, ni aucun message au-delà de `0x3F` à un objectif non reconnu (`bench_core.c`, `listed_size()`). C'est la politique de la carte, pas l'affirmation que l'objectif ne peut jamais écrire sa propre mémoire.

## 7. Comment chaque modèle s'écarte

### 7.1 Du F051

Analyse statique, non observé. Pareil sur les sept : les gardes et les catégories des types
`0x00`-`0x3E`, les deux variables d'état et leurs valeurs à la mise sous tension, le `0x0A` comme seul
auteur de la phase, l'arrêt du flux par le `0x0A`, le mécanisme des réponses différées, la porte du
§ 6.2, les tailles des blocs du flux.

| Modèle | S'écarte du F051 |
|---|---|
| F050 | aucune autre différence visible du boîtier établie au-delà de l'identité |
| A036 | **son `0x02` part en classe 2, avec un numéro de séquence, et ne remet pas l'état de réponse à libre** : un refus ne fait ni perdre une réponse en attente ni débloquer une réponse coincée (son automate complet n'a pas été suivi) ; pas de `0x3F` (borne de répartition `0x3F`) ; pas de continuation `0x0C` ; bit 1 de l'offset 1 du `0x07` à zéro ; `0x01` sans `3C` ni `3F` ; une commande de réglage de moins dans deux familles |
| A046 | pas de `0x3F` (borne de répartition `0x3F`) ; bit 1 de l'offset 1 du `0x07` à zéro ; `0x01` sans `3C` ni `3F` |
| A056 | aucun vu par le boîtier, au-delà de l'identité |
| A071 | aucun vu par le boîtier, au-delà de l'identité |
| A057 | l'offset 2 du `0x07` diffère (§ 1.2) ; aucune commande de stabilisation dédiée n'a été établie |
| les cinq zooms | le code qui remplit le flux diffère de celui des focales fixes ; le champ où un zoom publie sa focale courante n'a pas été isolé |

### 7.2 Ce qui n'a été lu que sur le F051

Le détail de la tâche de focus (§ 4), de l'iris, des étapes du homing (§ 3), du `0x16` et des codes du
`0x02` : sur les six autres, leur structure (gardes, gestionnaires, continuations) correspond à celle
du F051, et leur détail est inconnu. Le gestionnaire du `0x1D` du F050 correspond à celui du F051 ;
sur les autres, et entre les trois familles de moteurs de la gamme, la sémantique du `0x1D` est
inconnue.

### 7.3 De `protocol.md`

| Sujet | Vue commune (`protocol.md`) | Tamron |
|---|---|---|
| quand les messages d'init sont servis | Samyang : à tout moment (§ 6.1) | en phase init seulement, et état de réponse libre (§ 2.2) |
| trame erronée | Samyang : silence (§ 3.2) | un `0x02` (§ 2.3) |
| classe du `0x02` | Sony : classe 2 (§ 7.2) | classe 3 ; A036 classe 2 |
| `0x0A` | dispose à chaque `0x0A` sur le Samyang (§ 7.10) | une bascule ; disposition fixée au premier (§ 2.4) |
| réponse `0x0D` | `0D 01` (§ 7.13) | `0D 00` |
| cadencement du flux | Samyang : un `0x05` par `0x03`, un `0x06` par `0x04` (§ 6.2) | sa propre routine de trame ; pas besoin de `0x03`/`0x04` (§ 2.5) |
| unités du `0x1D` | unité 1 refusée par les deux fabricants (§ 7.4.2) | unités 1, 2 refusées en absolu ; 1, 3 en relatif ; `1D 01` (§ 4.2) |
| `0x1D` remplacé | Samyang accuse l'ancien (§ 7.4.2) | seulement le dernier (§ 4.4) |
| accusé du `0x1C` | `1C 00` sur Sony et Samyang (§ 7.4.1) | `1C 01` (§ 4.5) |
| offsets 5-6 du `0x07` | la version, octet de poids fort en premier sur le Samyang AF 135 (§ 7.7) | la version, en little-endian (§ 1.2) |
| `0x3F` | répondu par Sony et Samyang (§ 7.19) | en init seulement ; absent sur l'A036 et l'A046 |
| `0x16` | Samyang : réponse après l'arrêt des deux moteurs (§ 7.15) | en init seulement, `16 00` aussitôt (§ 5.6) |

---

## 8. Notre carte avec un Tamron

Ce que fait le code de ce dépôt ; rien de tout cela n'a rencontré un vrai Tamron.

- **Pas un Samyang.** Notre carte reconnaît un Samyang par son nom `0x3F` ou par une liste fermée de
  LensType2 ; un Tamron est déclaré « autre » à `bench_core` (`init.c`, `init_recognize()`). Elle lui
  envoie alors `08` et huit zéros (`body08_flags()`), et ne démarre la boucle `0x03`/`0x04` qu'après la
  réponse au `0x0A`, si bien qu'elle n'envoie aucun `0x03` pendant le homing, ce qu'un Tamron
  refuserait (`init.c`, `loop_start()`, `init_reply()`).
- **`0x3F`** juste après le `0x07`, en phase init : le F051 y répond ; l'A036 et l'A046 répondent un
  `0x02`, que notre carte ne décode pas (`protocol.md` § 7.2) : la requête court jusqu'à son échéance,
  est renvoyée, trois envois au plus, et l'init continue sans nom (`init.c`, `idempotent()`).
- **Le `0x0A` n'est jamais renvoyé** dans une session, parce qu'il fait basculer un Tamron (`init.c`,
  commentaire de `idempotent()`).
- **Un Tamron laissé alimenté en flux** pendant que la carte redémarre : il refuse le `0x01` par un
  `0x02`, si bien que le `0x01` court trois fois jusqu'à son échéance ; la réinitialisation douce de
  la carte, un `0x0A` seul, ramène alors l'objectif en init, et l'init est servie (`init.c`,
  commentaire de `INIT0A` ; `4_Firmware/sim/test/test_std.c`, scénario `stays_powered_reset`). Face au
  faux, le premier `0x01` après la poignée de main de la carte est mal lu : la dernière impulsion
  BODY_CS de la poignée de main fait fermer au faux un créneau de trame vide, et ce que le vrai F051
  fait d'un tel créneau n'est pas établi (`4_Firmware/sim/test/findings_std.txt`, scénario
  `stays_powered`).
- **Déplacements.** La carte envoie `1D lo hi 00 00` : absolu, en pas, sans attente, arrivée directe
  (`drive.c`, `drive_goto()`), une combinaison que le F051 sert (§ 4.2). Elle lit l'offset 60 du `0x05`
  comme le mouvement et les offsets 2-3 du `0x06` comme la position (`protocol.md` § 11, points 1 et
  2) ; sur un Tamron, d'après les analyses, l'offset 60 n'est pas mis par les déplacements commandés
  (`protocol.md` § 7.5) et les offsets 2-3 sont une position commandée (§ 2.5). La suite `test_std`
  fait jouer la carte contre le faux F051, qui publie la position mécanique en 2-3 et laisse l'offset
  60 à zéro (§ 9).

---

## 9. Où le faux F051 et les analyses divergent

| Sujet | Analyses | Faux F051 (`4_Firmware/sim/lens_std.c`) |
|---|---|---|
| offsets 2-3 du `0x06` | la position commandée d'il y a deux ticks moteur | la position mécanique (en-tête, S4 ; `build_content()`) |
| champs du flux | l'objectif remplit les offsets 20-29 et 60 du `0x05`, et en partie les offsets 11-38 du `0x06` (§ 2.5), et écrit un octet constant dans le bloc 15 du `0x05`, non publié | seuls l'offset 22 du `0x05` et les offsets 0-10 du `0x06` sont calculés ; tout autre octet reste nul, bloc 15 compris (S4) |
| la poignée de main et la couche physique | non lues dans le firmware Tamron | lues dans l'image et marquées établies (en-tête, « Couche physique » ; § 2.8) |
| la séquence de classe 1 | `protocol.md` § 3.4 : ce que l'objectif en fait est inconnu | le compteur du flux est fixé d'après elle (§ 2.5 ; `dispatch()`, `frame_tick()`) |
| la cible du `0x3C` | la limite logicielle du côté du signe | les commentaires des paramètres appellent les mêmes grandeurs les butées matérielles moins un décalage (`lens_std.h`, `hard_low`, `hard_high`) ; `0x3C` non modélisé |
| le déclencheur de la routine de trame | la VD ou une horloge interne de 16 666 µs, non établi | la VD, avec l'horloge interne comme paramètre (`frame_period_us`) |
| homing | le référencement fait bouger les modules | aucun mouvement ; après un délai, la position saute à `home_pos` (S8) |
| mouvement du focus | comportement d'asservissement ; aucune vitesse ni durée de tick mesurée | vitesse constante `steps_per_s`, sans rampe (S3) |
| `0x1D` | unités 3 (absolu) et 2 (relatif), bit 3, bits 4-5, bits 6-7 servis | comptés « non modélisés », la tâche posée puis abandonnée sans mouvement ni accusé (S6) |
| iris, `0x1B` | une condition sur le module d'iris | un délai, `iris_1b_us`, et une réponse en paramètre `r1b` (S5) |
| mode du lien au démarrage | choisi d'après le niveau d'une broche d'entrée ; le niveau qu'un boîtier impose n'est pas lisible | l'objectif est dans le mode de lien série (S2), et la même broche est la ligne de réception série de l'objectif (en-tête, « Couche physique ») |
| un créneau de trame vide | non lu | lit mal la trame suivante (`findings_std.txt`, `stays_powered`) |

---

## 10. Ce qui reste inconnu

- Tout ce qui est Tamron sur un fil : aucun Tamron n'a été branché ; aucun délai Tamron n'est connu
  (réponse, homing, phase du flux par rapport à la VD).
- **Quel front cadence le flux** (la VD ou une horloge interne), et donc si un objectif sans VD
  diffuse son flux (§ 2.5).
- **Le mode du lien au démarrage.** Les analyses le lisent d'après le niveau d'une broche d'entrée au
  moment où l'objectif configure son port série : bas, le lien série avec le boîtier ; haut, le lien
  de test, où l'objectif ne sert aucun message de monture. Le faux place cette configuration dans la
  poignée de main, après la montée de LENS_CS, et identifie la même broche comme la ligne de réception
  série de l'objectif (§ 2.8, § 9). Si les deux lectures tiennent, un boîtier dont la ligne TXD est
  haute à ce moment met l'objectif dans son lien de test ; notre carte tient TXD haut dès avant la
  poignée de main (`protocol.md` § 2). Ni le moment de la lecture ni cette conséquence n'ont été
  vérifiés.
- Ce que le F051 fait d'un créneau de trame vide (§ 8).
- Le bit 7 du `0x08` : quelle grandeur et quel jeu chaque valeur choisit (§ 2.7).
- Le sens des offsets 24-27 du `0x05` sur une focale fixe, et le champ de focale des zooms (§ 2.5,
  § 7.1).
- La source du `0x17` ; ce que laisse un `0x10` qui échoue ; la condition de clôture du `0x1B` ; le
  mode du `0x19` ; la cible du `0x3C` (§ 4.6) ; les champs du `0x1F` ; l'offset 0 de la réponse au
  `0x34`.
- Ce que l'objectif fait après un `0x16` (§ 5.6).
- Ce que l'A036 répond au `0x0C` (§ 5.3).
- Le détail de la tâche de focus, de l'iris et du homing sur les six modèles autres que le F051
  (§ 7.2), et si le stabilisateur de l'A057 est piloté par un champ d'un message existant.
- Si un message standard écrit l'EEPROM (§ 6.1), et ce qu'écrivent les six autres modèles.
- Que `0x4C` soit aussi un artefact dans les firmwares TECHART et Yongnuo, et `0x5A` dans celui de
  TECHART (§ 5.1).
- Quelle image décompile la seconde décompilation tenue sous le nom du F051 (§ 0).
