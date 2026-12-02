# V2 — les nettoyages et les sources de vérité signalés par Codex, vérifiés contre le code

[English](V2-nettoyages.md)

**Date** : 2026-10-27
**Dernière révision** : 2026-10-27
**Statut** : actif — vérification, aucune correction ; matière des tickets de correction (phase M du plan de l'atelier `plans/mitigations-2026-10.md`)
**Référencé par** : le ticket #814 (V2) ; les tickets de correction qui en sortiront

## 1. Base, méthode, vocabulaire

**Base.** La tête de `main`, `5fc392d`. Le firmware y est identique à celui que Codex a lu, `f094fc2` :
`git diff f094fc2 5fc392d -- 4_Firmware/components 4_Firmware/include 4_Firmware/main` est vide. Ce rapport ne change
aucun autre fichier : chaque `fichier:ligne` cité vaut donc sur la base de la PR comme sur sa tête. Les chemins sont relatifs
à `4_Firmware/` sauf mention contraire.

**Ce qui a été lu.** Le rapport d'audit de Codex (atelier `relecture/codex-audit-firmware-2026-10-26/`, § 3 à 6) et sa passe
de clôture (atelier `relecture/codex-cloture-2026-10-26/` : `RAPPORT.md`, `REEXAMEN_COPIES.md`, `INVENTAIRE_COPIES.csv`).
Chaque trouvaille a été confrontée au code source, à ses appelants (`grep` sur `components/`, `include/`, `main/` et `sim/`),
aux mutants (`sim/test/mutations.txt`, `sim/test/mutations_std.txt`), aux fautes du banc de fuzzing (`sim/fuzz/fautes.txt`)
et à ses harnais. Les numéros de ligne de Codex ont été recontrôlés un à un ; ceux qui ne tombent pas juste sont signalés
dans l'entrée.

**Ce qui a été mesuré.** Un essai sur le runner (run 3234, workflow d'essai retiré avant livraison), dans l'image du job
`firmware-build` (`espressif/idf:v5.3.2`, `riscv32-esp-elf-gcc` 13.2.0) : `bash 4_Firmware/build.sh`, puis `nm -S` sur nos
objets, `nm` sur l'ELF final, `sizeof` sur l'ABI de la cible (`-march=rv32imc_zicsr_zifencei -mabi=ilp32`), et les
énumérations LEDC du SDK. Les tailles de `nm` sont données ici en décimal. **Le firmware livré est compilé en `-Og`**
(aucune option d'optimisation dans `sdkconfig.defaults*` : le défaut d'ESP-IDF ; `-Og` sur les 863 unités de
`compile_commands.json`), avec `-ffunction-sections -fdata-sections` : ce qui suit vaut pour ce build-là. Le détail est au
§ 8. **Aucun temps n'a été mesuré** : il n'y a pas de carte ici, et un temps pris sur l'hôte ne dit rien de l'ESP32-C3.

**Verdicts.** *Confirmée* : le code dit ce que Codex dit. *Partielle* : le fait est vrai mais une partie de l'énoncé ou de
sa portée ne l'est pas (dit dans l'entrée). *Infirmée* : le code ne dit pas ce que Codex dit.

**Traitements.** *Corriger* : un ticket de correction peut partir sur les faits établis ici. *Documenter* : le code reste,
son commentaire ou son contrat change. *Garder* : rien ne change, avec la raison. *Soumettre à l'humain* : une décision
manque que ni le code ni ce rapport ne prennent ; elle est nommée. Les rangements de Codex (« facultatif », « conserver »)
ne sont pas repris d'office : la règle de l'humain, une source de vérité dédoublée se traite quand elle est signalée, et
« un mineur vu est un défaut » (`CLAUDE.md`, § Doctrine) s'appliquent à chaque entrée.

**La preuve de base d'un pur nettoyage**, citée dans les entrées sous le nom « preuve standard » : `bash 4_Firmware/run.sh`
vert (la suite, mutants compris : `sim/test/mutants.sh` y est joué), chaque mutant dont le texte `-` change réancré **avec
la même règle `=`** et tué par le même programme, et, pour un fichier que lie un harnais du banc, `fuzz.sh rejoue-tout` et
`fuzz.sh mord <harnais>` sur les harnais qui le lient (`sim/fuzz/README.md`, § Les commandes). Pour du code que seule la
carte compile (`*_board.c`, `phy.c`, `host_usb.c`, `main.c`, les `CMakeLists.txt` ; `store.c`, lui, est compilé par
`test_store`, `sim/test/programmes.sh:36`), aucun test hôte ne le joue :
la preuve d'un nettoyage qui ne change que des expressions constantes est **l'objet compilé identique** (`objdump -d` et
`objdump -s` du `.c.obj` avant et après, dans l'image du job `firmware-build`), plus le build vert.

## 2. Synthèse

| ID | Objet | Verdict | Traitement proposé |
|---|---|---|---|
| R01 | `x.now` de TRANSACTION | confirmée | corriger |
| R02 | `have07` | confirmée | corriger |
| R03 | `in.samyang` | confirmée | corriger |
| R04 | `rs_mark` | confirmée | corriger |
| R05 | relais `ack()` | confirmée | corriger |
| R06 | retour de `command()` | confirmée | corriger |
| R07 | second `s.now = e.t_us` | confirmée | corriger |
| R08 | généricité de `name_3f()` | confirmée | corriger, après S02 |
| R09 | morceaux hexadécimaux du journal | confirmée | corriger (mise en forme seule) |
| S01 | échelle des diaphragmes | confirmée | corriger |
| S02 | longueur des noms | confirmée | corriger |
| S03 | format CUSTOM 3 + 16 = 19 | confirmée | corriger, sans toucher `bench_core` |
| S04 | `LEN04`, `LEN06` | confirmée | corriger ; le lieu du contrat de mise en page à soumettre à l'humain |
| S05 | table des sens du journal | confirmée | corriger |
| S06 | `N_REF` | confirmée | corriger |
| S07 | résolution et maximum de la LED | confirmée | corriger |
| S08 | résolution et pas de la VD | confirmée | corriger |
| S09 | `L(pct)` et `BSK_LED_FULL` | confirmée | corriger |
| S10 | ligne du journal 320 / 600 | confirmée | corriger |
| S11 | noms des tâches `phy`, `store` | confirmée | corriger (macro), à confirmer par l'humain |
| S12 | politique d'avertissements CMake ×6 | confirmée | corriger |
| S13 | `LT2_135` et le `8` de la liste | confirmée | corriger |
| S14 | nombres de tentatives | partielle | soumettre à l'humain |
| S15 | période et péremption du capteur | partielle | soumettre à l'humain (assertion proposée) |
| O01 | deux copies des paramètres | confirmée, mesurée | garder |
| O02 | l'instantané complet de la LED | confirmée, mesurée | corriger (par C27) |
| O03 | travail répété à valeur égale | confirmée ; gain non conclu | garder |
| O04 | `memset` de l'instantané | confirmée, mesurée | garder |
| O05 | fonctions sans appelant embarqué | confirmée, mesurée (absentes de l'image) | garder |
| O06 | valeurs réservées | confirmée | garder |
| C06 | TXN : réponse lue après `ack` | confirmée | documenter |
| C07 | TXN : places retenues, WAIT | confirmée | documenter |
| C08 | TXN : constructeurs plus larges que leurs usages | confirmée | documenter et assertions de compilation |
| C09 | = R01, R02, R03, R04, R07 | — | voir ces entrées |
| C10 | = S01 | — | voir S01 |
| C11 | = S02, S03 (et R08) | — | voir ces entrées |
| C12 | = S04, S05, S06, S10 (et R09) | — | voir ces entrées |
| C13 | = S07, S08, S09, S13 | — | voir ces entrées |
| C21 | le réexamen des copies | confirmée (une incohérence de compte chez Codex) | rien à corriger dans le firmware au titre de C21 |
| C26 | cache `duty` de la LED | confirmée ; effet sur la carte non conclu | soumettre à l'humain |
| C27 | la LED ne garde que le passé lu | confirmée, mesurée | corriger |
| C28 | miroirs des trames périodiques | partielle | soumettre à l'humain, recommandation : garder |

## 3. Suppressions et simplifications (R01 à R09)

### R01 — `x.now` de TRANSACTION

**Verdict : confirmée.** Le champ est déclaré `components/txn/txn.c:78` (Codex dit `:80`, qui est `late`). Il n'est lu
qu'à `components/txn/txn.c:153`, dans `at()` (`:151`), pour être réécrit ; `at()` est appelée à `:158`
(`bsk_txn_request`), `:322` (`bsk_txn_on_event`) et `:343` (`bsk_txn_tick`). Aucune autre occurrence de `x.now` dans
`components/`, `sim/*.c` ou `sim/test/*.c`.

- **Invariant qui rend la suppression sûre** : aucun calcul d'échéance, aucune émission, aucun résultat ne lit `x.now` ;
  les instants utiles sont les arguments (`now_us`), les échéances (`x.deadline`, `x.at03`, `x.at04`) et `x.real`
  (`:79`, lu par `on_time()`, `:255`), qui **reste**.
- **Lecteurs** : aucun, hors `at()`.
- **Tests** : aucun test ne lit `x.now` (statique). **Mutants** : deux remplacements l'emploient,
  `sim/test/mutations.txt:5992` (`release(x.now)`, règle : la boucle arrêtée émet ce qui attendait le 0x04) et
  `sim/test/mutations.txt:6350` (`d = x.now > due ? …`, règle R2 : la fenêtre jugée contre l'instant reçu). Seul leur texte
  `+` change ; ils sont à reformuler en gardant leur règle, par exemple `release(x.real)` pour le premier et
  `uint64_t d = 0;` (toujours à l'heure, la conséquence même de la règle R2 violée) pour le second — au ticket de les choisir
  et de montrer qu'ils restent tués par `test_session_script`. **Fuzzing** : aucun harnais ne lit `x.now` ; aucune faute de
  `sim/fuzz/fautes.txt` ne le nomme.
- **Preuve à exiger** : la preuve standard ; les deux mutants reformulés tués, `t_txn_cancel`, `t_custom_held_abort` et
  `t_pair_late` verts ; `fuzz.sh rejoue-tout`.
- **Traitement : corriger.**

### R02 — `have07`

**Verdict : confirmée.** Déclaré `components/session/lens_rx.h:18`, écrit `components/session/lens_rx.c:138` (et remis à
zéro par le `memset` de `lens_rx_forget`, `:33`). Aucune lecture dans `components/`, `include/` ni `main/`. La
reconnaissance lit `lens_type2` (`components/session/init.c:70`, `:72`), la clé de la marque `have_id` et `id`.

- **Invariant** : `have07` vrai si et seulement si la réponse de l'init au 0x07 faisait au moins 12 octets ; ce fait n'a
  aucun consommateur de production. `lens_type2` vaut 0 sans lui, et 0 est déjà « inconnu » pour ses lecteurs
  (`components/session/session.c:710`, `lens_id_product` « 0 sans lui »).
- **Lecteurs** : le banc de fuzzing seulement, `sim/fuzz/fuzz_lens_rx.c` : les textes des propriétés `:41-44`, la
  vérification `C_DRAP05` `:88-91` (« have07 implique have_id, lens_type2 à 0 sans have07 »), la vérification `C_ID`
  `:156-159`, la trace de fin `:194-196`. `sim/fuzz/RAPPORT.txt:519` le cite dans une trace historique, qui reste telle quelle.
- **Tests, mutants, fautes** : aucun test de `sim/test`, aucun mutant, aucune faute de `fautes.txt` ne le nomme.
- **Ce qu'il faut reformuler** : `C_DRAP05` devient « `lens_type2` non nul implique `have_id` » ; `C_ID` garde la
  comparaison de `have_id`, `id` et `lens_type2` avant et après un 0x07 hors de l'init. La propriété ne perd que ce que
  `have07` ajoutait sans lecteur.
- **Preuve à exiger** : la preuve standard ; `fuzz.sh mord <sortie> fuzz_lens_rx` (les fautes `P4 identite`, `P4 drapeaux05`
  doivent encore mordre) et `fuzz.sh rejoue-tout`.
- **Traitement : corriger.**

### R03 — `in.samyang`

**Verdict : confirmée.** Déclaré `components/session/init.c:55`, affecté avec `in.lens` à `:71-72`, dans
`init_recognize()` seulement ; à zéro avec `in` (`:232`), et `BSK_BENCH_OTHER` vaut 0 (`include/bsk_bench_core.h:33`).
Donc `in.samyang == (in.lens != BSK_BENCH_OTHER)` dans tout état atteignable.

- **Lecteurs** : `components/session/init.c:85` (`body08_flags`), `:192` (le journal `* std … samyang=`), `:213` (la boucle
  lancée avec le 0x10). Aucun hors de `init.c`.
- **Mutants à réancrer** (textes `-` qui contiennent `in.samyang`) : `sim/test/mutations.txt:684`, `:712`, `:717`, `:4872`,
  `:4877`, `:4882`, `:5502`, `:5507`, `:5512`, et `sim/test/mutations_std.txt:598`. **Fuzzing** : `fuzz_session` enveloppe
  `bsk_txn_samyang` (`sim/test/programmes.sh:83`), qui reçoit `in.lens`, inchangé.
- **Preuve à exiger** : la preuve standard, les dix mutants réancrés tués ; `t_cold_start`, `t_name_3f`, `t_custom_others`
  et la suite standard (`test_std`) verts ; `fuzz.sh rejoue-tout`.
- **Traitement : corriger** (un prédicat nommé sur `in.lens`, aucune seconde valeur stockée).

### R04 — `rs_mark`

**Verdict : confirmée.** `components/session/restore.c:34` ; écrit `:147` (`s.m.position`), lu seulement `:177`.

- **Invariant** : `s.m` n'est écrit qu'à `components/session/restore.c:120`, dans `restore_plan()`, appelée seulement par
  `boot_decide()` (`components/session/session.c:318`), elle-même seulement depuis l'étape `S_MARK`
  (`components/session/session.c:443`, `:511`). Pendant RESTORING l'étape est `S_WATCH` (`components/session/session.c:324`,
  `:273`) : `s.m.position` ne change pas entre `restore_start()` et la fin du retour.
- **Lecteurs** : `restore_track()` (`:177`). À garder : `rs_via` (change au premier trajet), `rs_key`, `rs_fmin`, `rs_fmax`
  (la référence du départ, `changed()`, `:157-162`).
- **Mutants** : `sim/test/mutations.txt:3466` (texte `-` avec `s.rs_mark`). **Fuzzing** : aucun harnais ne le lit.
- **Preuve à exiger** : la preuve standard ; les tests de retour (direct, dépassement, cible atteinte, `changed`, q, perte
  pendant le retour : `test_session_script`, `test_session135`) ; `fuzz.sh rejoue-tout` (`fuzz_session`, `fuzz_rtc`).
- **Traitement : corriger.**

### R05 — le relais `ack()` → `session_ack()`

**Verdict : confirmée.** `components/session/session.c:147-155` (`ack`), `:158` (`session_ack`, qui ne fait que l'appeler) ;
`ack` n'a pas d'autre appelant. **Mesure** (run 3234, `-Og`) : les deux fonctions existent séparément dans
`session.c.obj`, `session_ack` fait 18 octets de code : le relais n'est pas effacé par le compilateur dans ce build.

- **Invariant** : un seul appelant, dans la même unité de traduction ; aucune frontière de module.
- **Lecteurs** : `session_ack` est appelé par `components/session/cmd.c` et `components/session/motion.c:76`. Le
  `-Wl,--wrap=session_ack` de `fuzz_session`, `fuzz_hote` et d'un troisième harnais (`sim/test/programmes.sh:83`, `:91`,
  `:102`) n'enveloppe que les appels d'une autre unité : il voit le même point de passage si le corps passe dans
  `session_ack`.
- **Mutants à réancrer** : `sim/test/mutations.txt:1464` et `:1469` nomment la fonction `ack` ; leur texte `-` est
  inchangé, la fonction de l'en-tête de bloc devient `session_ack`. À garder : la file pleine (`:149-152`), défendue par le
  mutant `:1469` (`t_acks`).
- **Preuve à exiger** : la preuve standard ; `t_acks` ; `fuzz.sh rejoue-tout` (les harnais qui enveloppent `session_ack`).
- **Traitement : corriger.**

### R06 — le retour de `command()`

**Verdict : confirmée.** `components/host/host.c:208-214` rend un `bsk_ack_t` ; ses cinq appels l'ignorent :
`:348`, `:404`, `:409`, `:427`, `:462`. `deposit()` (`:181`) garde son retour, lu par `command()` et par d'autres chemins
(`:821`). **Mesure** : `command` est une fonction de 78 octets de `host.c.obj` en `-Og`, qui rend une structure de
12 octets par valeur ; le gain d'un `void` n'a pas été mesuré.

- **Lecteurs du retour** : aucun. **Mutants** : aucun bloc n'est ancré dans `command`. **Fuzzing** : `fuzz_hote` et
  `fuzz_ligne` compilent `host.c` ; aucune faute ne touche `command`.
- **Preuve à exiger** : la preuve standard ; `test_host`, `test_host135` ; `fuzz.sh rejoue-tout`.
- **Traitement : corriger.**

### R07 — le second `if (e.t_us > s.now) s.now = e.t_us`

**Verdict : confirmée.** `components/session/session.c:673-674`. `run(t)` (`:548-558`) ne sort de sa boucle que par
`break` et finit par `if (t > s.now) s.now = t` (`:557`) ; `s.now` n'est écrit qu'à `:555`, `:557` et `:674`, toujours
vers le haut. Au retour de `run(e.t_us)`, `s.now >= e.t_us` : la ligne `:674` ne peut rien changer. Une seule tâche
(`include/bsk_session.h:15`).

- **Lecteurs** : la ligne n'a pas d'effet ; ce qui lit `s.now` ensuite (`on_event`) le lit inchangé.
- **Mutants** : aucun texte `-` ne contient la ligne. Les dix blocs ancrés dans `bsk_session_step` gardent leur texte.
- **Preuve à exiger** : la preuve standard ; `t_lag_audit`, `t_lag_waits`, `t_step_bound` ; `fuzz.sh rejoue-tout`
  (`fuzz_session`, `fuzz_rtc`).
- **Traitement : corriger.** Ne pas toucher `s.real`, lu par `acted()` (`components/session/session.c:178`), d'où
  `settle()` compte ses délais (`:192`) : l'heure réelle des actions, distincte de l'heure historique (§ 6 de l'audit).

### R08 — la généricité de `name_3f()`

**Verdict : confirmée.** `components/session/lens_rx.c:147-159`, un seul appel, `:161`, avec `pub.name` et `sizeof
pub.name` (65, `components/session/lens_rx.h:52`). La boucle `:151` borne `i - NAME_OFF` à `NAME_MAX` (64, `:146`), donc
`k <= 64 < 65` : `k >= out_size` (`:155`) est faux pour ce seul appel. `i` part de `NAME_OFF` et ne décroît pas :
`i > NAME_OFF ? i - NAME_OFF : 0` (`:153`) vaut `i - NAME_OFF`.

- **Invariant** : `NAME_MAX < sizeof pub.name`, qu'une assertion de compilation dit mieux qu'une garde d'exécution. Cette
  relation est celle de S02 : la traiter d'abord.
- **À garder** : longueur reçue, caractères 0x20..0x7E, guillemet refusé, arrêt au NUL, espaces de fin, nom vide
  (données de l'objectif).
- **Mutants** : aucun bloc n'est ancré dans `name_3f` (aucune de ses gardes n'est défendue par un mutant). **Fuzzing** :
  la propriété `C_NOM` de `sim/fuzz/fuzz_lens_rx.c` (son oracle écrit à la main, `:95`, `k > 64`) et la faute
  `sim/fuzz/fautes.txt:43-45` (`P4 nom`), dont le texte `-` est dans la boucle de `name_3f` et doit rester trouvable une
  fois.
- **Preuve à exiger** : la preuve standard ; `t_name_3f` ; `fuzz.sh mord <sortie> fuzz_lens_rx` (`P4 nom` mord encore) et
  `fuzz.sh rejoue-tout`.
- **Traitement : corriger, après S02.**

### R09 — la mise en forme des morceaux hexadécimaux du journal

**Verdict : confirmée.** Les mêmes deux instructions (le repère `+<off>/<n>#<id>` puis `" %02X"` par octet) sont écrites
deux fois : `components/journal/journal.c:311-314` dans `hex_lines()` et `:379-382` dans la branche entière de
`frame_all()` (Codex cite `:304-315` et `:377-383`, les deux corps). Le repère est une forme **contractuelle** :
`7_Docs/PROTOCOL.md:149`. Deux écrivains d'un même format du contrat : c'est une source de vérité dédoublée.

- **Ce que la correction ne doit pas fusionner** : le plafond et les pertes partielles de `hex_lines()` (`:315-327`, ticket
  #405), les références et l'oubli de `frame_all()` (`:368-372`, `:384-389`). Seule la mise en forme d'un morceau, qui rend
  sa longueur, est commune.
- **Mutants** : trois textes `-` contiennent la ligne du repère, `sim/test/mutations.txt:1608`, `:1690` et
  `sim/test/mutations_std.txt:581` ; ils changent si l'appel au helper la remplace. 7 blocs sont ancrés dans `hex_lines`,
  12 dans `frame_all` (dont 1 de `mutations_std.txt`) ; leurs autres textes ne changent pas si la forme des boucles reste.
  Le texte `+` de `sim/test/mutations.txt:6027` recopie la mise en forme sans la nommer : il reste compilable.
- **Fuzzing** : `fuzz_journal` (`fuzz.sh enum` ; fautes `sim/fuzz/fautes.txt:110-115`).
- **Preuve à exiger** : la preuve standard ; `test_journal` (morceaux, `* lost`, LOG ALL) et la reconstruction des traces
  (`sim/test/jdecode.c`) ; `fuzz.sh enum` et `fuzz.sh mord <sortie> fuzz_journal`.
- **Traitement : corriger**, la mise en forme seule.

## 4. Sources de vérité (S01 à S15)

### S01 — l'échelle des diaphragmes

**Verdict : confirmée.** Deux tables de 34 crans : `THIRDS` en codes, `components/session/ring.c:32-34`, et `thirds` en
f/×10, `components/host/host.c:277-278`. Recalculées ici, `round(256 × (2·log2(f/10) + 16))` sur les 34 valeurs de
`host.c` donne exactement les 34 codes de `ring.c`.

- **Sites** : `ring.c:32` (le cran le plus proche en codes, la bague, `ring.c:89`) ; `host.c:277` (le nom usuel d'une
  ouverture relue, `fnum_x10_from_ap_code`, `host.c:279-290`).
- **Fait que Codex ne dit pas** : les deux tables sont **déjà confrontées cran par cran** à une liste écrite à la main,
  `SCALE` de `sim/test/test_session_script.c:3382` (code, nom usuel, sonde), par `t_thirds` (`:3419`) : une divergence
  rougit aujourd'hui la suite. Le dédoublement reste une maintenance en deux lieux.
- **Propriétaire naturel** : l'échelle en codes est celle de la commande (SESSION, `ring.c`) ; HOTE dépend déjà de
  SESSION (`components/host/CMakeLists.txt`, `PRIV_REQUIRES session`). Une table de couples `{code, fnum_x10}` dans
  SESSION, exportée par son en-tête public, ne crée aucune dépendance nouvelle. Pas de flottant dans la bague.
- **Ne dérive pas** : `SCALE` de `t_thirds`, qui reste écrite à la main.
- **Mutants à réancrer** : quatre blocs mutent les tables elles-mêmes, `sim/test/mutations.txt:7877`, `:7882` (`ring.c`,
  premier et dernier cran) et `:7887`, `:7892` (`host.c`) ; deux textes `-` nomment `THIRDS` ou `N_THIRDS`
  (`sim/test/mutations.txt:3000`, `:3005`, tués par `t_ring_aperture`). Les quatre premiers sont tués par `t_thirds` : la
  table unique doit garder un mutant par cran faussé de chaque côté (code et f/×10).
- **Preuve à exiger** : la preuve standard ; `t_thirds` inchangé et vert.
- **Traitement : corriger.**

### S02 — la longueur des noms d'objectif

**Verdict : confirmée.** Trois tableaux de 65 : `include/bsk_contract.h:147` (`lens_name`),
`components/session/lens_rx.h:52` (`name`), `components/host/host.c:46` (`pos_name`) ; la limite 64,
`components/session/lens_rx.c:146`. Deux copies prennent la taille de leur destination et supposent l'égalité :
`components/session/session.c:716` et `components/host/host.c:113`.

- **Lecteurs** : `init_recognize()` (`components/session/init.c:69`), l'instantané, `keep_position()` et `identity()` de
  HOTE (`host.c:104-114`, `:247-254`), la LED non.
- **Propriétaire naturel** : le contrat, `include/bsk_contract.h` (le type publié `bsk_status_t` y est ; `lens_rx.c`
  l'inclut déjà) : une capacité, NUL compris, dont `NAME_MAX` se déduit.
- **Ne dérive pas** : la table ExifTool (`components/host/lens_names.c`, générée, autre origine), l'oracle `k > 64` de
  `sim/fuzz/fuzz_lens_rx.c:95`, le tampon de `sim/test/test_std.c:85` (un nom du faux objectif).
- **Mutants** : les textes `-` de `sim/test/mutations.txt:970` (`sizeof st->lens_name`), `:4603`, `:4618`, `:4623`
  (`h.pos_name`) restent trouvables si les noms de champs ne changent pas ; seul le type de déclaration change.
- **Preuve à exiger** : la preuve standard ; l'objet compilé identique pour `host.c`, `session.c`, `lens_rx.c` (les
  expressions sont constantes) ; `fuzz.sh mord <sortie> fuzz_lens_rx`.
- **Traitement : corriger.**

### S03 — le format CUSTOM : en-tête 3, données 16, message 19

**Verdict : confirmée.** `BSK_CUSTOM_DATA` (16), `include/bsk_session.h:136` ; la requête de 19,
`components/session/cmd.c:176` ; la réponse jugée sur 19, `:221` ; les données copiées depuis l'offset 3, `:224` ; le
tampon `cu.data[BSK_CUSTOM_DATA]`, `:40`.

- **Propriétaire naturel** : `cmd.c`, seul constructeur du message de service et seul lecteur de sa réponse ; l'en-tête
  (3) et la taille (3 + 16) s'y nomment, `BSK_CUSTOM_DATA` restant la part publique.
- **Ne dérive pas** : la taille 19 du 0x40 dans la liste blanche, `components/bench_core/bench_core.c:86`
  (`listed_size`) — une règle du fil, indépendante, qui doit pouvoir attraper une erreur du constructeur ; et les attendus
  de `test_bench_core`.
- **Mutants** : textes `-` qui contiennent `19` ou `msg + 3` : `sim/test/mutations.txt:5585`, `:5592`, `:5627`, `:5632`.
- **Preuve à exiger** : la preuve standard (ces quatre mutants réancrés tués : `t_custom`, réponse courte) ; l'objet
  `cmd.c.obj` identique ; `test_bench_core` inchangé.
- **Traitement : corriger, sans toucher `bench_core`.**

### S04 — `LEN04` et `LEN06` du journal

**Verdict : confirmée.** `components/journal/journal.c:35` (`LEN04` 14) et `:36` (`LEN06` 40). 14 est
`BSK_TXN_LOOP04_LEN`, `include/bsk_txn.h:106` ; 40 est aussi `LEN06` de `components/session/lens_rx.c:15` (l'offset des
accusés derrière le 0x06).

- **Lecteurs** : `periodic_tx()` et `periodic_rx()` (`journal.c:288`, `:294`, ce qui est tu sous LOG ON) ; la recherche
  des accusés (`lens_rx.c:88`).
- **Propriétaires naturels** : pour 14, TRANSACTION, qui construit le 0x04 (`bsk_txn.h:106`) ; mais le journal est appelé
  par TRANSACTION (`txn.c:95-96`) et n'inclut pas son en-tête : l'inclure pour une macro fait remonter une dépendance.
  Pour 40, aucune des deux unités : la longueur du 0x06 suit la mise en page que l'init demande par son 0x0A
  (`components/session/init.c:28`, et `components/journal/journal.c:362`, « après un 0x0A (la mise en page du 0x05
  et du 0x06 change) » ; `components/txn/txn.c:27-28`). Un petit en-tête de mise en page du flux, sous `include/`, inclus
  par la SESSION et le journal, serait ce propriétaire.
- **Ne dérive pas** : la taille 14 du 0x04 dans `listed_size` (`components/bench_core/bench_core.c:83`), règle du fil indépendante ;
  les attendus de `test_journal`.
- **Mutants** : `sim/test/mutations.txt:1277` (`LEN06` 40 → 42 dans `lens_rx.c`) et les blocs `:1543-1574`
  (`periodic_rx`, `periodic_tx`, textes `-` avec `LEN06`, `LEN04`) : à réancrer si les noms changent.
- **Décision manquante** : le lieu de ce contrat de mise en page (un en-tête nouveau, ou `bsk_phy.h`). C'est un choix
  d'architecture à faire une fois ; il n'invalide pas le constat.
- **Preuve à exiger** : la preuve standard ; objets identiques ; `fuzz.sh mord` sur `fuzz_journal` et `fuzz_lens_rx`.
- **Traitement : corriger ; le lieu du contrat soumis à l'humain.**

### S05 — la table des sens du journal

**Verdict : confirmée.** `components/journal/journal.c:500` (`d`) et `:512` (`DIR`), toutes deux `{"unknown", "inc",
"dec"}` dans l'ordre de `bsk_approach_t` (`include/bsk_mark.h:18-20`).

- **Propriétaire naturel** : une table privée de `journal.c`, indexée par les valeurs de l'énumération (initialiseurs
  désignés).
- **Mutants à réancrer** : `sim/test/mutations.txt:3362` (`d[]`), `:3542`, `:3547`, `:7336`, `:7341` (`DIR`).
- **Preuve à exiger** : la preuve standard (ces cinq mutants réancrés tués par `test_journal`) ; `fuzz.sh enum`.
- **Traitement : corriger.**

### S06 — `N_REF`

**Verdict : confirmée.** `components/journal/journal.c:39` (5), `:52` (`KEYS[N_REF]`, cinq initialiseurs), `:78`
(`ref[N_REF]`). Un initialiseur retiré laisserait une case `{false, 0x00}` sans erreur de compilation.

- **Correction** : `KEYS[]` sans taille, `N_REF` par `sizeof`. **Mutants** : aucun texte `-` ne contient `N_REF` ni `KEYS[`.
- **Preuve à exiger** : la preuve standard ; objet `journal.c.obj` identique.
- **Traitement : corriger.**

### S07 — la résolution et le maximum du PWM de la LED

**Verdict : confirmée.** `components/led/led_board.c:34` (`LEDC_TIMER_14_BIT`) et `:36` (`(1u << 14) - 1u`).
**Mesure** (SDK du run 3234) : `LEDC_TIMER_1_BIT = 1` puis valeurs consécutives, `LEDC_TIMER_14_BIT` vaut 14
(`hal/include/hal/ledc_types.h:108`, `:121` d'ESP-IDF 5.3.2) ; `(1u << LED_RES) - 1u` est donc exact.

- **Lecteur** : `put()`, `led_board.c:44`.
- **Tests** : aucun (`led_board.c` est la carte seule, `led_board.c:4`) ; aucun mutant, aucune faute.
- **Preuve à exiger** : le build ; l'objet `led_board.c.obj` identique.
- **Traitement : corriger.**

### S08 — la résolution et le nombre de pas de la VD

**Verdict : confirmée.** `components/phy/phy.c:88` (`LEDC_TIMER_13_BIT`, qui vaut 13, `ledc_types.h:120`) et le
littéral 8192 deux fois, `:613-614` (la durée basse de la VD).

- **Tests** : aucun (`phy.c` est la carte seule) ; aucun mutant.
- **Preuve à exiger** : le build ; l'objet `phy.c.obj` identique.
- **Traitement : corriger.**

### S09 — `L(pct)` et `BSK_LED_FULL`

**Verdict : confirmée.** `include/bsk_led.h:21` (`BSK_LED_FULL` 10000u), `components/led/led.c:14`
(`L(pct) ((pct) * 100)`) ; `led_board.c:44` divise par `BSK_LED_FULL`.

- **Attention au type** : `BSK_LED_FULL` est non signé ; `L()` alimente des `int16_t` (`seg_t`, `led.c:19`) et des calculs
  `int32_t` (`level`, `fault`) : l'expression doit rester signée (par exemple `(pct) * (int32_t)(BSK_LED_FULL / 100u)`).
- **Mutants** : les 16 blocs ancrés hors fonction dans `led.c` (tables, macros, `L(…)` dans leurs textes) restent
  trouvables si le nom `L` reste.
- **Preuve à exiger** : la preuve standard (`test_led`) ; objet `led.c.obj` identique.
- **Traitement : corriger.**

### S10 — la ligne du journal, 320 chez le producteur, 600 chez le consommateur

**Verdict : confirmée.** `components/journal/journal.c:37` (`LINE_MAX` 320) ; `components/host/host_usb.c:51`
(`JOURNAL_LINE` 600) et `:164` (le tampon). `bsk_journal_take()` tronque à `cap` et consomme l'entrée entière
(`journal.c:155-158`). **Mesure** : le tampon `b` de `journal_task` fait 600 octets de `.bss` (run 3234) ; à 320,
280 octets de `.bss` en moins (statique, pas de pile).

- **Producteurs** : `vline()` (`journal.c:252-257`, tampon `LINE_MAX`), `hex_lines()` et `frame_all()` (bornés par
  `PRE_FITS`, `:48`), `diff_line()` (`:347`, borne `w + 8 >= cap` à `:353`), la ligne `* lost` (`m[24]`, `:131`). Aucune ligne ne
  dépasse 319 octets. La preuve exécutée existe déjà : `fuzz.sh enum` de `fuzz_journal` énumère les formats à leurs
  bornes sous ASan, et la faute `sim/fuzz/fautes.txt:111-113` (le tampon de `vline` réduit à 64) le fait mordre.
- **Propriétaire naturel** : le journal ; une capacité publiée dans `include/bsk_journal.h`, que `host_usb.c` inclut déjà.
- **Preuve à exiger** : le build ; `fuzz.sh enum` et `fuzz.sh mord <sortie> fuzz_journal` ; la preuve standard
  (`test_journal`).
- **Traitement : corriger.**

### S11 — les noms des tâches `phy` et `store`

**Verdict : confirmée.** Créées sous `"phy"` (`components/phy/phy.c:854`) et `"store"`
(`components/store/store.c:129`), cherchées par ces chaînes `components/host/host_usb.c:201`, `MUST` à `:202`.

- **Ce que coûte un renommage oublié** : `bsk_host_stacks()` n'est appelée que par `DEBUG` (`components/host/host.c:686`) ;
  le `MUST` (`abort()`) redémarre alors la carte au premier `DEBUG`, pas au démarrage, et la session en cours avec elle. Aucun test hôte ne le voit
  (`host_usb.c` est la carte seule ; les tests lient `sim/stacks_sim.c`).
- **Intention à respecter** : le commentaire `host_usb.c:194-195` a écarté d'**élargir les en-têtes**, « que les PHY et le
  magasin simulés implémentent aussi ». Une macro de nom (`#define`) dans `include/bsk_phy.h` et `include/bsk_store.h`
  n'ajoute rien à implémenter aux doubles simulés ; un accesseur, si.
- **Preuve à exiger** : le build ; les objets identiques (mêmes chaînes) ; `test_store` vert ; un `DEBUG` sur la carte, s'il
  y en a une.
- **Traitement : corriger par une macro de nom, à confirmer par l'humain** (le commentaire `:194` est une décision
  antérieure).

### S12 — la politique d'avertissements, recopiée six fois

**Verdict : confirmée.** La même ligne `target_compile_options(… -Wextra -Wconversion -Wshadow -Werror=extra
-Werror=conversion -Werror=shadow)` et le même commentaire dans `components/host/CMakeLists.txt:16`,
`components/led/CMakeLists.txt:16`, `components/phy/CMakeLists.txt:16`, `components/sensor/CMakeLists.txt:18`,
`components/store/CMakeLists.txt:15`, `main/CMakeLists.txt:12`.

- **Fait utile au ticket** : le périmètre est une décision (commit `7f11b00`, ticket #539, audit M9) : « les composants
  que seul ESP-IDF compile ». `session`, `txn`, `journal`, `bench_core` ne la reçoivent pas ; la suite hôte les compile en
  `-std=c11 -Wall -Wextra -Wpedantic -Werror` (`run.sh:56`), **sans** `-Wconversion` ni `-Wshadow`. La correction ne doit
  pas étendre la politique en silence ; l'étendre serait un autre ticket.
- **Propriétaire naturel** : une fonction CMake locale au projet, appliquée aux mêmes six composants ; pas un réglage
  global d'ESP-IDF ; l'exception `hal/gpio_ll.h` de `phy.c` reste où elle est.
- **Preuve à exiger** : le build ; les options de chaque unité identiques avant et après (`compile_commands.json`) ;
  comme au ticket #539, un avertissement injecté dans chaque composant fait encore échouer le build sur le runner.
- **Traitement : corriger.**

### S13 — `LT2_135` et le `8` de la liste

**Verdict : confirmée.** `components/session/init.c:17` (`LT2_135` 8u) et `:67` (la liste, qui écrit `8`).

- **Mutants** : `sim/test/mutations.txt:955` (la liste sans 8) est à réancrer ; `:5575` (`LT2_135` 8u → 9u) change de
  portée : il changera aussi la liste. Le 135 de `t_custom` reste reconnu par son nom, déclaré `SAMYANG` et non
  `SAMYANG135`, donc refusé : le mutant devrait rester tué ; au ticket de le montrer.
- **Preuve à exiger** : la preuve standard ; objet `init.c.obj` identique.
- **Traitement : corriger.**

### S14 — les nombres de tentatives

**Verdict : partielle.** Trois constantes valent 3 : `TRIES01` (`components/session/init.c:15`, les essais du 0x01),
`SENDS` (`init.c:16`, « un message ponctuel, trois envois au total au plus (décision de l'humain) ») et `SENDS`
(`components/session/motion.c:22`, « décision de l'humain : trois envois du 0x1D (et du 0x1C) au total au plus »).
`TRIES01` est une autre règle, écrite comme telle (`init.c:133`, « le 0x01 et le reset soft ont leurs propres essais »).
Les deux `SENDS` invoquent une décision de l'humain dans des termes voisins ; le code ne dit pas si c'est **une** règle.

- **Mutants** : `sim/test/mutations.txt:3947` (`SENDS` de `init.c`) et `:3999` (`SENDS` de `motion.c`), plus `:2454`,
  `:2459` (`TRIES01`). Unifier les deux `SENDS` rendrait `:3947` et `:3999` identiques (même mutation, même texte) :
  `SUITES.md` n'en garde qu'un.
- **Décision manquante** : « trois envois au plus pour tout message ponctuel » est-elle une règle unique ?
- **Traitement : soumettre à l'humain.** Si oui, une constante partagée par `init.c` et `motion.c` ; sinon, rien.

### S15 — la période et la péremption du capteur

**Verdict : partielle.** `include/bsk_sensor.h:32-33` : deux valeurs indépendantes, 1000 ms et 3 000 000 µs ; le
commentaire `:29-31` dit « trois périodes ». Mais **le contrat fixe les deux en absolu** : `7_Docs/PROTOCOL.md:84` (« La
carte lit le capteur une fois par seconde », « quand la dernière lecture réussie a plus de 3 s ») et `:206` (`stale` :
« aucune lecture réussie depuis 3 s »). Une formule `3 × période` ferait changer en silence une valeur du contrat si la
période changeait.

- **Lecteurs** : `sensor_board.c:85` (la période) ; `sht40.c:151` (la péremption).
- **Ne dérive pas** : l'attendu de `t_judge` (`sim/test/mutations.txt:6938-6946`), écrit à la main.
- **Proposition** : garder deux constantes, toutes deux du contrat, et les lier par une assertion de compilation
  (`STALE_US == 3 × PERIOD_MS × 1000`) : un changement de l'une oblige à décider de l'autre, sans qu'aucune ne dérive.
- **Traitement : soumettre à l'humain** (la relation « trois périodes » est-elle voulue, ou seulement la valeur 3 s ?).

## 5. Surdimensionnements (O01 à O06)

### O01 — deux copies des paramètres de session

**Verdict : confirmée, mesurée.** `s.p = *p` (`components/session/session.c:630`) et `in.p = *p`
(`components/session/init.c:233`), jamais réécrites ensuite. La SESSION lit sept délais (`handshake_ms`, `home_ms`,
`still_ms`, `first05_ms`, `probe05_ms`, `retry_wait_ms`, `lost_ms`), l'init quatre (`init_ms`, `name_ms`, `info_ms`,
`init_home_ms`) ; `keep` et `warm` ne sont lus que par `bsk_session_init` (`p->`).

- **Mesuré** (run 3234) : `sizeof(bsk_session_params_t)` = 52 octets sur l'ABI de la cible ; deux copies, 104 octets de
  `.bss`, dans `s` (296 octets) et `in` (128). Les champs lus font 44 octets : 60 octets au plus à gagner, sur 21 816 de
  `.bss` (232 624 octets de DRAM libres).
- **Ce n'est pas une source de vérité dédoublée** : même origine, aucune écriture après l'init.
- **Traitement : garder.** 60 octets contre deux sous-structures privées et leur projection, une transformation qui peut
  être fausse. Garder un pointeur à la place changerait le contrat : `include/bsk_session.h:57-59` ne demande pas à
  l'appelant de garder ses paramètres vivants, et `main/main.c:76` les tient dans la pile d'`app_main`.

### O02 — la LED garde tout l'instantané

**Verdict : confirmée, mesurée.** `d.prev` (`components/led/led.c:71`), copié entier à chaque évaluation
(`led.c:223`, toutes les 10 ms, `include/bsk_led.h:22`) ; `observe()` (`led.c:148-171`) n'en lit que six informations.
**Mesuré** : `bsk_status_t` fait 132 octets sur l'ABI de la cible ; `d` fait 208 octets, en `.data` (initialisé,
`ceiling = 100`) : il coûte aussi 208 octets d'image. Les six informations tiennent dans une douzaine d'octets.

- **Traitement : corriger, par C27.**

### O03 — le travail répété sans changement

**Verdict : confirmée ; gain non conclu.** `last_op` réécrit à chaque observation en READY ou FAULT
(`components/host/host.c:136-138`) ; `restore_note()` (`components/session/restore.c:73-90`) reconstruit la clé, la somme
FNV et réécrit la mémoire RTC à chaque pas READY (`components/session/session.c:668`).

- **Non mesuré** : le temps sur l'ESP32-C3 demande la carte. Une mise à jour sur changement retiendrait de nouveaux états
  à invalider (cible, sens, clé, position) : un cache de plus.
- **Traitement : garder** tant qu'aucune mesure sur la carte ne montre un coût.

### O04 — le `memset` de l'instantané

**Verdict : confirmée, mesurée.** `components/session/session.c:700` ; les 24 membres de `bsk_status_t`
(`include/bsk_contract.h`) reçoivent ensuite une valeur, `:701-730`. **Mesuré** : 132 octets mis à zéro par appel.

- **Ce qu'il fait encore** : il fixe les octets de remplissage, recopiés tels quels par `d.prev = *st` (`led.c:223`), et
  donne 0 à un membre ajouté plus tard sans affectation. Aucun lecteur ne compare la représentation (aucun `memcmp` sur un
  `bsk_status_t` dans `components/` ni `sim/`).
- **Traitement : garder.**

### O05 — les fonctions sans appelant embarqué

**Verdict : confirmée, mesurée.** `bsk_session_next` (`components/session/session.c:685`), `bsk_txn_loop_on`
(`components/txn/txn.c:289`), `phy_raw` (`components/phy/phy_common.c:74`), `rx_deadline` (`:122`), `pres_deadline`
(`:151`) n'ont d'appelant que dans `sim/` ; `pend_t` (`components/phy/phy_common.h:127`) n'est lu que par la PHY simulée.
**Mesuré** : les cinq fonctions sont **absentes de l'ELF final** (run 3234 ; compilées en sections séparées,
`-ffunction-sections`, l'édition de liens les a retirées) : elles ne coûtent aucun octet à la carte.

- **Traitement : garder** (elles servent la simulation et les tests ; l'image ne les porte pas).

### O06 — les valeurs réservées

**Verdict : confirmée.** `CMD_HOME` et `CMD_RING_SET` jamais déposées (`include/bsk_contract.h:54`, `:66`, « gardée pour que
les membres » gardent leur valeur ; `components/session/cmd.c:290`) ; `MOTION_PLANNING` sans producteur
(`include/bsk_contract.h:31`) ; `E_REJECTED` et `E_IDENTITY` « levée nulle part » (`include/bsk_err.h:64`, `:71`).
- **Mesuré** : une valeur d'énumération ne coûte rien en mémoire ; leurs noms dans les tables de jetons quelques octets.
- **Traitement : garder** (valeurs numériques stables du contrat) ; une réduction serait un changement de contrat, pas un
  nettoyage.

## 6. Les constats de la passe de clôture (C06 à C13, C21, C26 à C28)

### C06 — TXN : la réponse lue après l'accusé

**Verdict : confirmée.** `components/session/session.c:526-528` : la cause lue (`bsk_txn_error`), puis `bsk_txn_ack()`
(IDLE), puis `bsk_txn_reply()` ; l'en-tête dit la réponse lisible « en DONE » (`include/bsk_txn.h:173`). Ça marche parce
que `x.reply` n'est réécrit qu'à `components/txn/txn.c:332`. `cmd_custom_poll()` lit la réponse avant l'accusé
(`components/session/cmd.c:214`, `:227`).

- **Ce qu'on ne peut pas faire** : déplacer l'accusé après `on_reply()` : `init_reply()` dépose la requête suivante
  (`components/session/init.c:96`) et l'accusé la remettrait en IDLE.
- **Traitement : documenter** — `bsk_txn.h:173` dit que la réponse reste lisible après l'accusé, jusqu'à la trame suivante
  qui répond, ce que fait le code. Preuve : la suite (aucun code ne change).

### C07 — TXN : places retenues et WAIT

**Verdict : confirmée** (un durcissement, pas un défaut). `bsk_txn_held_end()` indexe `x.held[place]` sans borne au-delà de
`place >= x.n_held` (`components/txn/txn.c:212-217`) ; son seul appelant borne `k < BSK_TXN_HELD_MAX`
(`components/session/motion.c:256`). `req_held` distingue WAIT retenu et WAIT émis (`txn.c:77`, `:331`, `:345`).

- **Traitement : documenter** la précondition `place < BSK_TXN_HELD_MAX` dans `include/bsk_txn.h:92-96`. Rien d'autre :
  aucun chemin fautif.

### C08 — TXN : des constructeurs plus larges que leurs usages

**Verdict : confirmée** (durcissement). Les `memcpy` d'`emit` (`components/txn/txn.c:93`), de `bsk_txn_request` (`:159`),
de `hold` (`:131`) et de `bsk_txn_attach` (`:201`) précèdent `bench_core` ; `bsk_txn_loop03/04` (`:189-197`) ne bornent pas
`off`. Tous les appelants passent des tailles et des offsets constants ; `drive.c` le vérifie déjà à la compilation
(`components/session/drive.c:24`, `:48`), `ring.c` aussi (`components/session/ring.c:37`).

- **Traitement : documenter et assertions de compilation** aux autres constructeurs constants (`init.c`, `session.c:127`
  pour `AP_OFF + 3`), comme `drive.c`. `bench_core` reste ce qu'il est : il juge une autorisation, pas une borne de
  tampon.

### C09 — l'état mort et les copies dérivables

**Correspondance** : `x.now` = R01, `have07` = R02, `in.samyang` = R03, `rs_mark` = R04, le second maximum de `s.now` =
R07. Non revérifié ici : voir ces entrées.

### C10 — l'échelle des diaphragmes

**Correspondance** : S01.

### C11 — les dimensions des noms et du paquet CUSTOM

**Correspondance** : S02 (le nom) et S03 (CUSTOM) ; R08 en dépend.

### C12 — les dimensions du journal

**Correspondance** : S04 (`LEN04`, `LEN06`), S05 (les sens), S06 (`N_REF`), S10 (la ligne) ; la « seule boucle de rendu
hexadécimal » est R09.

### C13 — les échelles PWM et le 135

**Correspondance** : S07 (LED), S08 (VD), S09 (`L(pct)`), S13 (`LT2_135`).

### C21 — le réexamen des copies

**Verdict : confirmée** : le réexamen (`REEXAMEN_COPIES.md`) retire bien le « conserver » global et répartit les 33
familles de `INVENTAIRE_COPIES.csv`. Vérifiées contre le code :

- K01 (`duty`) : seul usage, `components/led/led_board.c:45-46` — C26 ci-dessous.
- K02, K03 (`prev`, `fam`) : six informations lues, `fam` égal à `family(prev.session_state)` à la fin de chaque
  évaluation — C27 ci-dessous.
- K05 (repli Moonlite) : `components/host/host.c:43-46`, `:104-114`, `:790-794` ; ce repli est dans le contrat
  (`7_Docs/PROTOCOL.md`), son retrait est C29, hors de V2.
- K15 (`rs_mark`) : R04.
- K22, K23 (miroirs de la paire) : C28 ci-dessous.
- K26 (instantané local) : reconstruit à chaque appel, `components/session/session.c:697-731` ; aucune copie persistante
  côté SESSION.
- K27 (capteur) : `mine` privé, `shared` publié sous section critique, copie locale du lecteur
  (`components/sensor/sensor_board.c:77-86`, `:107-113`).
- K32 (paramètres) : O01.
- K33 : R01, R02, R03.

**Une incohérence de compte chez Codex** : `REEXAMEN_COPIES.md` annonce « 4 POLITIQUE » ; l'index du `RAPPORT.md` en
porte 3 (C03, C05, C29) plus C04 « MIXTE », et la note finale de `RAPPORT.md` le dit (« POLITIQUE passe de 4 à 3 »). Les 29
constats se comptent 2 + 3 + 1 + 5 + 8 + 9 + 1. Sans effet sur le firmware.

- **Traitement** : rien à corriger au titre de C21 ; ses familles sont traitées dans leurs entrées.

### C26 — le cache `duty` de la LED

**Verdict : confirmée ; l'effet sur la carte non conclu.** `duty` (`components/led/led_board.c:39`, Codex dit `:38`) n'est
lu que par le test d'égalité `:45` et écrit `:46` après deux appels LEDC réussis. **Mesuré** : 4 octets de `.data`.

- **Ce n'est pas un pur nettoyage** : sans lui, `ledc_set_duty` et `ledc_update_duty` sont appelés à chaque service, 100
  fois par seconde (`BSK_LED_TICK_US`, `include/bsk_led.h:22`), au lieu de chaque changement. L'effet sur la sortie PWM et
  sur la cadence de la tâche de SESSION n'est pas mesurable ici : aucun test hôte ne joue `led_board.c`
  (`led_board.c:4`), et il n'y a pas de carte.
- **Ce qu'il protège** : rien de métier ; il évite des appels au pilote (introduit avec le fichier, ticket #234, aucun
  incident).
- **Preuve à exiger** : le build ; sur la carte, la LED observée sans scintillement à intensité constante et la marge de
  la tâche de SESSION (`DEBUG`, marges de pile et `pair_late`) inchangée.
- **Traitement : soumettre à l'humain** — 4 octets et un test contre 100 appels par seconde au pilote, dont l'effet ne se
  prouve que sur la carte.

### C27 — la LED ne garde que le passé qu'elle lit

**Verdict : confirmée, mesurée.** `observe()` lit du précédent `session_state`, `CAP_LIMITS_REPORTED` (par `measured()`),
`focus_position`, `aperture_current`, `mark_sets`, `mark_clears` (`components/led/led.c:159-170`). `d.fam`
(`led.c:72`) est égal à `family(d.prev.session_state)` à la fin de chaque `bsk_led_eval` (`led.c:151-154`, `:216-223`).
**Mesuré** : `d` = 208 octets en `.data`, dont `prev` = 132.

- **À garder** : `t_fam`, `t_act`, `t_step`, `dir`, `punct` : des débuts d'événement, qui ne se recalculent pas du présent.
- **Mutants** : 18 blocs ancrés dans `observe`, dont les textes `-` lisent `p->…` (`sim/test/mutations.txt`, blocs
  `led.c | observe`) : à réancrer sur la nouvelle mémoire. `d.fam` est lu par le texte `-` de `sim/test/mutations.txt:4408`
  et par cinq textes `+` d'`intensity` (`:4284`, `:4456`, `:4461`, `:4466`, `:4471`) : sans `d.fam`, ils ne compilent plus
  et sont à reformuler, chacun avec sa règle.
- **Preuve à exiger** : la preuve standard (`test_led` ; mutants réancrés, mêmes règles) : première évaluation, famille
  contre étape dans F_INIT, arrivée, gestes de marque, perte de CAP_LIMITS_REPORTED.
- **Traitement : corriger.**

### C28 — les miroirs des trames périodiques

**Verdict : partielle.** Les trois relations existent : `s.ap` et quatre octets du 0x03
(`components/session/session.c:124-128`), `af_left` et le bit AF (`components/session/drive.c:31-35`), le rôle et le bit
du 0x04 (`components/session/ring.c:70-77`). Mais :

- chaque couple a **un seul écrivain**, une fonction qui pose les deux ensemble, sur une seule tâche ; `drive.c:8-9` écrit
  l'invariant ;
- les octets de la trame ne sont **jamais relus** comme un état : `x.m03` et `x.m04` ne sont lus que par l'émission
  (`components/txn/txn.c:271`, `:279`). Ce sont des registres de sortie, pas une seconde autorité.
- La construction « à la préparation de la trame » que propose Codex ferait demander à TRANSACTION l'état de la SESSION,
  une dépendance qui remonte (`CLAUDE.md`, § Build, « aucune ne remonte »), ou un rappel de plus.

- **Traitement : soumettre à l'humain, recommandation : garder**, et borner les setters par C08.

## 7. Les « à garder » de Codex : l'échantillon vérifié

**Choisis** : ceux dont l'erreur serait la plus coûteuse (le verrou de la PHY, la frontière du codec, la RTC), ceux qui
touchent une entrée R ou S de ce rapport (R07 et C16, S10 et C20, R04 et C22), et ceux dont l'argument se réfute en
quelques lignes (le double `have08`, `busy`, la longueur de clé du magasin). **Non échantillonnés** : C18 (les helpers de
`phy_common.h`, joués par `test_phy` et `fuzz_rx`), C23 (l'ordre mémoire du journal, que la lecture seule ne prouve pas et
que ce rapport ne prétend pas prouver), C25 (les scripts de build, joués par la CI à chaque run), et les autres lignes du
§ 6 de l'audit.

| Garde | Verdict et sources |
|---|---|
| C16 — `state` et `step` ne sont pas deux copies | confirmée : `S_WATCH` sert READY et RESTORING (`components/session/session.c:71`, `:516`) ; `S_NONE` sert OFF et FAULT (`:213`, `:291`). Garder. |
| C17 — le second contrôle du verrou | confirmée : `lock_open()` (`components/phy/phy.c:330`) avant l'appel au pilote, puis `lock_held()` (`:340`) ou `lines_held()` (`:682`) qui rejoue `cut()` si D2 est tombé pendant l'appel (`:610`, `:621`, `:707`, `:711`). Garder. |
| C19 — `fr_scan` et `fr_decode` | confirmée : `fr_scan` (`components/phy/phy_common.c:52-62`) juge l'incomplet puis appelle `fr_decode` (`:61`), qui revalide (`:40-44`) ; `fr_decode` est aussi appelée seule (`sim/test/test_phy.c`, `sim/fuzz/fuzz_rx.c`). Garder. |
| C20 — `vline` et la longueur de ses lignes | confirmée, avec sa précondition : `vline` passe à `put` la longueur que rend `vsnprintf` (`components/journal/journal.c:254-256`), sûre parce que chaque format tient sous `LINE_MAX` ; c'est ce que `fuzz.sh enum` vérifie sous ASan (`sim/fuzz/fautes.txt:111-113`). Garder ; S10 s'appuie dessus. |
| C22 — la reprise RTC relue sous somme et sens | confirmée : `components/session/restore.c:65` (somme FNV, sens au plus `BSK_APPROACH_DECREASING`) avant tout réemploi. Garder. |
| C24 — `now_us > at_us` avant la soustraction | confirmée : `components/sensor/sht40.c:151` ; défendue par le mutant `sim/test/mutations.txt:6943-6946` (`t_judge`). Garder. |
| § 6, ouverture : `have08` deux fois | confirmée : `session_aperture()` (`components/session/cmd.c:82-89`) est aussi appelée par la bague (`components/session/ring.c:89`, `:130`) et sur un 0x08 (`components/session/session.c:568`), sans `aperture_cmd()` (`cmd.c:100`). Garder. |
| § 6, mouvement : `busy` | confirmée : `motion_restore()` lance un mouvement sans `busy` (`components/session/motion.c:215`) ; seule une commande le pose (`:210`) : non dérivable de l'état de mouvement. Garder. |
| § 6, magasin : la longueur de clé | confirmée : `components/store/store.c:134`, au point d'entrée, avant la copie dans un tampon fixe. Garder. |
| § 6, `bench_core` | confirmée : la dernière autorisation des octets émis (`components/bench_core/bench_core.c:91-100`) ; un interdit de `CLAUDE.md`. Garder. |

## 8. Mesures (run 3234)

Build de `4_Firmware/build.sh` dans `espressif/idf:v5.3.2`, `-Og`, `-ffunction-sections -fdata-sections`.

| Mesure | Valeur |
|---|---|
| Image totale (`idf.py size`) | 291 256 octets |
| DRAM utilisée / totale | 88 672 / 321 296 octets (`.bss` 21 816, `.data` 7 456) |
| `sizeof(bsk_status_t)` | 132 |
| `sizeof(bsk_session_params_t)` | 52 |
| `sizeof(bsk_session_keep_t)` | 24 |
| `sizeof(bsk_frame_t)` | 252 |
| `s` de `session.c` / `in` de `init.c` | 296 / 128 octets (`.bss`) |
| `d` de `led.c` | 208 octets (`.data`) |
| `duty` de `led_board.c` | 4 octets (`.data`) |
| `b` de `journal_task` (`host_usb.c`) | 600 octets (`.bss`) |
| `x` de `txn.c` / `j` de `journal.c` | 1 896 (`.data`) / 9 536 (`.bss`) |
| `session_ack` / `ack` (`session.c`) | 18 / 98 octets de code, deux fonctions |
| `command` (`host.c`) | 78 octets de code |
| `bsk_session_next`, `bsk_txn_loop_on`, `phy_raw`, `rx_deadline`, `pres_deadline` dans l'ELF | absents |
| `LEDC_TIMER_13_BIT`, `LEDC_TIMER_14_BIT` (ESP-IDF 5.3.2) | 13, 14 (`hal/include/hal/ledc_types.h:108`, `:120-121`) |

## 9. Ce qui n'est pas conclu

- **Les temps** (O03, O04, C26) : aucune mesure sur l'ESP32-C3 sans carte. Ce qui manque : une carte et un compteur de
  cycles autour de `bsk_session_status`, `restore_note` et `put` de `led_board.c`.
- **L'effet de C26 sur la LED** : il ne se voit que sur la carte.
- **Les gains de code exacts** de R05, R06 et des corrections C27 : ils demandent le diff compilé ; seuls les ordres de
  grandeur des données sont mesurés ici.
