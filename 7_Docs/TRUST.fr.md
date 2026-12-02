# Le rapport de confiance du firmware

[English](TRUST.md)

> **Périmètre.** Cette révision porte sur le firmware de `main` au commit `13f5621` (firmware 1.3) et sur les
> vérifications citées ci-dessous. Elle remplace la révision du 2026-10-25 (commit `0bff024`), que l'historique git
> garde. Le seul essai sur la carte v1.0 a porté la release v1.0.0 (construite sur `be2e877`), pas ce firmware : tout ce
> qui a été mergé après `be2e877` n'est vérifié que par les suites hôte et le banc de fuzzing (§ 1).

**Date** : 2026-10-25
**Dernière révision** : 2026-11-03
**Statut** : actif — auto-évaluation du firmware de `main` au commit `13f5621` (firmware 1.3) ; traduction anglaise complète : `TRUST.md`
**Référencé par** : `README.md` (§ Interfaces et développement, § Interfaces and development), `7_Docs/TRUST.md`, `7_Docs/README.md`, `7_Docs/README.fr.md`, `7_Docs/MANUAL.md` (§ Where implementation knowledge lives), `7_Docs/MANUAL.fr.md` (§ Où vit la connaissance du code), `CLAUDE.md` (§ Doc)

Ce document dit comment le firmware de Basilisk a été produit et vérifié, ce qui est prouvé, ce qui est jugé solide et
ce qui reste faible, pour qu'on puisse décider, preuves à l'appui, de brancher sur la carte un objectif de plusieurs
centaines d'euros. C'est une **auto-évaluation** : il est écrit par un agent de la flotte qui n'a pas écrit le firmware,
et jugé comme toute livraison. Il ne revendique aucun label extérieur. Ses sources externes sont deux revues de
**Codex**, un autre LLM, aux biais différents de ceux du producteur : l'audit du 2026-10-23 (sa conclusion,
`audit-basilisk-conclusion-qualifiee.md`, et son registre de 44 observations, `audit-basilisk-registre.csv`) et la
revue de clôture du 2026-10-26 (`relecture/codex-cloture-2026-10-26/` : `RAPPORT.md`, et `CONSTATS.json`, 29 constats
C01 à C29). Leurs rapports sont gardés dans l'atelier et ne sont pas publiés : on en cite la conclusion et les constats,
dont les annexes A et B donnent le sort.

Il décrit le code de `main` au commit `13f5621`. Depuis la révision précédente, 50 PR ont été mergées
(`git log --first-parent --merges 0bff024..13f5621`) : le banc de fuzzing (F1 à F4), la vérification de la revue de
clôture contre le code (V1, V2) et ses correctifs (M1 à M8), l'enregistrement d'un objectif, les noms et les
commentaires du code en anglais (§ 4).

## 1. Ce que promet le firmware

**Les fonctions.** Mettre l'objectif sous tension et l'initialiser dès qu'il est monté ; piloter le focus et
l'ouverture ; publier ce que l'objectif rapporte (position, bornes, ouverture, nom) ; garder une position, la marque,
dans la carte ; traiter le retrait, la perte de liaison et le redémarrage ; enregistrer, pour le laboratoire, ce qui
passe sur le bus (ci-dessous). Le contrat est `7_Docs/PROTOCOL.md` ; les lettres `f r e a d s c` restent compatibles
Pinefeat octet pour octet.

**Le sens des résultats.** Trois stades ne se confondent pas :

- **commande acceptée** : `ok` à `f<n>` dit que le goto est admis, dans les bornes, rien de plus ; les bornes rejugent
  ensuite chaque envoi de son `0x1D`, au départ différé et aux renvois (`PROTOCOL.md` § 2, ligne `f<n>` ; #830) ;
- **déplacement terminé** : se lit ensuite, `e` puis `g` : `ok` arrivé, `aborted`, `stall`, ou `unconfirmed` quand
  l'arrêt n'a été ni accusé ni suivi d'immobilité (`PROTOCOL.md` § 2, ligne `g`) ;
- **marque rangée** : `js` ne répond `ok` qu'une fois la marque écrite en NVS, `er store` sinon (`PROTOCOL.md` § 2,
  ligne `j` ; #747), et reçoit toujours sa réponse : un appui long relâché pendant l'écriture est refusé `er busy` (#825).

`q` répond une fois le `0x1C` parti, ou en erreur : un arrêt émis, pas encore confirmé
(`PROTOCOL.md` § 2, ligne `q` ; #743).

**Le périmètre de compatibilité.**

| Niveau | Objectifs | Preuve |
|---|---|---|
| Branché sur la carte v1.0 | Samyang AF 135 F1.8 FE | déclaration de l'humain, 2026-11-02 : alimentation et identification, branchement et retrait à chaud, marque, focus, ouverture, le logiciel répond ; **release v1.0.0** (firmware 1.3, `be2e877`), pas le firmware de `main` (ci-dessous) |
| Branchés sur une carte, relevé précédent | Samyang AF 135 F1.8 FE, Sony FE 24-105 F4 G OSS | relevé du mainteneur, 2026-10-19, non publié : init, homing, marque, goto, bouton, commutateur, `p0`/`p1`, retrait à chaud, échange d'objectif ; firmware 0.9 |
| Tirés de traces | le 135 (`4_Firmware/traces/`, 2026-09-20), le Sony (`7_Docs/E-Mount/traces/`, 2026-10-08, #544) | `replay` rejoue chaque paire tracée, 100 % attendu ; les trames du Sony nourrissent la PHY scriptée |
| Simulés seulement | Tamron F051 (`4_Firmware/sim/lens_std.c`) | jamais branché ; un écart déclaré, `sim/test/findings_std.txt` |

Les autres Samyang reconnus par signature (`PROTOCOL.md` § 2, « Recognised Samyang ») ne sont ni branchés ni simulés.

**L'essai sur la carte v1.0.** Ce qu'en a déclaré l'humain (le 2026-11-02, précisé le 2026-11-03 ; atelier,
`scratchpad.md`) :

- la carte v1.0, après un réglage de la tolérance des pogo pins ;
- le firmware de la release GitHub v1.0.0, publiée le 2026-10-20, construite sur `be2e877` : `v` y rend `1.3`
  (`PROJECT_VER`, `4_Firmware/CMakeLists.txt` à ce commit) ;
- l'objectif Samyang AF 135 F1.8 FE ;
- ce qui fonctionne : l'alimentation et l'identification, le branchement et le retrait à chaud, la marque, le focus,
  l'ouverture ; le logiciel répond ;
- la limite constatée : le connecteur USB-C ne fonctionne que dans un sens. D'après la lecture du schéma
  (`1_Board/Basilisk-v1.0_1-Schematics.pdf`, CN1 ; atelier, `scratchpad.md`, 2026-11-02), D+ et D- ne sont reliés qu'à
  A6 et A7, pas à B6 et B7. C'est une hypothèse, à confirmer par le routage ou à l'ohmmètre, et à corriger à la
  prochaine révision de la carte ;
- l'humain refera l'essai avec le firmware final.

Aucun relevé de cet essai n'est publié : ce paragraphe rapporte ce qui a été déclaré, rien de plus.

**Ce que l'essai ne couvre pas.** Tout ce qui a été mergé après `be2e877`, 90 PR (`git log --first-parent --merges
be2e877..13f5621`), n'a été vérifié que par les suites hôte et, pour le code d'avant M1 à M8, par les campagnes de
fuzzing (§ 4) ; rien n'en a tourné sur la carte. Cela comprend les correctifs de l'audit de Codex (annexe A : de #672
à #789), ceux de la revue de clôture (M1 à M8, annexe B) et l'enregistrement d'un objectif. Le firmware de `main` rend
`1.3`, comme la release v1.0.0 (`4_Firmware/CMakeLists.txt:15`) : `v` ne distingue pas les deux.

**L'enregistrement d'un objectif.** `CAPTURE START`, `STOP` et `DUMP` (#841 pour la carte, #851 pour la page de banc ;
contrat : `PROTOCOL.md` § 3.2) rangent en RAM les lignes que `LOG ALL` écrirait, sans plafond ni perte, et les
déchargent à la demande, au rythme du lecteur. Rien n'est envoyé à l'objectif, rien n'est écrit en flash (décision de
l'humain, `PROTOCOL.md` § 3.2) ; l'enregistrement est perdu au redémarrage. Le tampon de 112 Ko est en RAM statique,
réservé au build, jamais pris au tas (`4_Firmware/components/host/host_usb.c:39`, `:56`). La marge qu'il laisse au tas
est estimée, pas mesurée sur la carte : de l'ordre de 56 Ko libres (`PROTOCOL.md` § 3.2) ; `heap_free` et `heap_min` de
`DEBUG` la mesureront. Les tests : `test_journal` (`t_capture_lines`, `t_capture_cap`, `t_capture_form`,
`t_capture_chunks`, `t_capture_full`), `test_host` (`t_capture`, un lecteur lent), `test_session135` (`t_capture_bus`,
un scénario du faux 135 joué trois fois, le journal de `LOG ALL` ligne pour ligne) et `test_host135` (`t_heap`). Le
déchargé sur l'USB (`host_usb.c`) n'est joué par aucun test hôte (`7_Docs/SUITES.md`, « What no host test plays »), et
l'enregistrement est absent de la release v1.0.0.

## 2. Comment il est organisé pour le tenir

| Choix | Implémentation | Exceptions |
|---|---|---|
| Une seule tâche décide | la boucle de `app_main`, `main/main.c:53-61` : la session, puis HÔTE | les interruptions de `phy.c` (la coupure au retrait), les tâches de réception, USB, journal, magasin, capteur : elles transportent, ne décident pas (O36) |
| Un seul chemin vers l'objectif | `bench_core` seul appelle l'émission, sur liste blanche (`components/bench_core/bench_core.c`, `PROTOCOL.md` § 1, règle 7) ; en amont, la boîte de commandes refuse une commande hors de son contrat avant tout rétrécissement de son argument (#818) | `CUSTOM WRITE`, au seul 135, décision de l'humain (`svc135_allowed`) ; le `0x09` de l'init, que tout boîtier envoie, touche un drapeau d'accessoire du V-AF 24, réserve écrite en tête de `listed_size` |
| Un seul décodeur, qui valide | `session/lens_rx.c` : une valeur hors domaine est publiée inconnue (#728) ; une trame non lue ne touche à rien (#819), un `0x05` court ne publie pas les champs qu'il ne porte pas (#825) | aucune |
| Un propriétaire par donnée | le maintien de `p0` (#709), l'admission des gotos et du retour (#763), le cycle du mouvement (#767) ; les dimensions et les échelles recopiées que V2 relève, dérivées d'une seule source (M3 à M8, annexe B : C09 à C13) | HÔTE prédit encore l'admission hors `ready` (B4 (a), § 4) |
| Stockage, USB, capteur hors du contrôle | tâches et files à part ; une NVS en panne laisse le focus utilisable (#676) ; l'enregistrement, dans la tâche USB (§ 1) | — |
| Files bornées | `phy.c:667-670`, `store.c:113-114`, anneau du journal de 8 Ko (`journal.c:18`) ; chaque perte comptée (`evq_drop`, `dropped` de `DEBUG`) | — |
| Bornes mesurées, jamais codées | celles du `0x06`, resserrées de 5 pas (`lens_rx.c:75-76`) ; un goto hors d'elles est refusé (`motion.c:198`), et n'est pas émis si elles l'excluent à un envoi de son `0x1D` (#830) | X = 200 pas d'approche sur le 135 (`PROTOCOL.md` § 7) |

## 3. Ce qui protège l'objectif

Trois propriétés distinctes : la **protection de l'objectif** (rien d'écrit, pas de ligne pilotée sans ses rails,
coupure au retrait), la **bonne exécution du mouvement** (arriver où on l'a dit), la **disponibilité du focuser**
(revenir au service).

| Situation | La carte commande | Elle observe | Si l'observation manque | Vérifié par |
|---|---|---|---|---|
| Branchement | rien avant l'insertion confirmée | le contact XDETECT, anti-rebond | aucun démarrage | `test_phy` (anti-rebond), `test_session135` ; relevé du 2026-10-19 (firmware 0.9) ; branchement à chaud à l'essai de la release v1.0.0 (§ 1) |
| Démarrage | rail logique, rail moteur au moins 50 ms après, lignes au moins 50 ms après, poignée de main | LENS_CS, réponses de l'init | trois `0x01`, reset soft, `recovering` ; au 4e échec, `fault` (`PROTOCOL.md` § 7) | init comparée à la trace `4_Firmware/traces/sy135-2026-09-20-astro-normal.txt` (`test_session135`) ; délais sous retard (#689, #691) |
| Déplacement | un `0x1D` dans les bornes, rejugées à chaque envoi | position et mouvement du `0x06`/`0x05` | départ constaté en 1 s, immobilité en 10 s (`motion.c:16-17`), renvois, puis `stall` et `0x1C` ; l'immobilité exige 300 ms de `0x06` sans lacune de plus de 100 ms (#830) | `test_session_script`, `test_stop_goto135` |
| Arrêt | `0x1C` | accusé, immobilité | trois envois en 4,5 s, puis `unconfirmed` | #743, #787 |
| Retrait | coupure des rails et des lignes en interruption, hors de la session (`phy.c:167-178`, `201-217`) | XDETECT | rien : la coupure ne dépend que du contact | logique jouée dans `test_phy` ; `phy.c` en lecture ; durée : l'anti-rebond de 2 ms (`phy_common.h:83`) plus la prise de l'interruption, aucune mesure dans le dépôt ; retrait à chaud au relevé du 2026-10-19 et à l'essai de la release v1.0.0 |
| Objectif muet | rien de neuf | les flux `0x05`/`0x06` | 2 s sans l'un : ses données inconnues ; sans les deux : perte, reprise 3 s après, rails maintenus (`session.c:226-235`, `lost_ms` et `retry_wait_ms` en `:589-590`) | `t_loss`, `t_resume_*` de `test_session_script` ; six scénarios de panne de Codex (O38) |

`test_session135` vérifie après chaque commande qu'aucune ligne n'est pilotée sans les deux rails (`7_Docs/SUITES.md`,
« The simulated PHY »). Ce qu'aucun test hôte ne joue (`phy.c`, la vraie NVS, `host_usb.c` et le tampon de
l'enregistrement, `sensor_board.c`, `led_board.c`, `main.c`) est démontré en lecture dans son en-tête ou au banc
(`7_Docs/SUITES.md`, « What no host test plays »). Le seul essai sur la carte v1.0 a porté la release v1.0.0 (§ 1) ;
aucun essai du firmware de `main` n'est connu.

## 4. Sur quoi repose la confiance

**Contrôles mécanisés** (un script échoue, en CI, `.gitea/workflows/ci.yml`) :

- la liste blanche, `test_bench_core`, et `send_guard.sh` qui refuse une copie où un autre appelant émet ;
- **1 638 mutants** (`mutations.txt` 1 537, `mutations_std.txt` 101, recomptés au commit `13f5621` ; 1 565 au commit
  `0bff024`) : chacun doit être tué ;
- les 15 programmes C rejoués sous ASan et UBSan, `-Werror` partout (`4_Firmware/run.sh`, recomptés au commit
  `13f5621`) ;
- le rejeu des traces réelles (`replay`) ;
- au build, la console muette, le chien de garde en panique et l'ISR de l'UART en IRAM (`4_Firmware/build.sh:17-35`),
  la garde de la NVS (`nvs_guard.py`, `build.sh:63`) ;
- le driver INDI construit et joué sous libindi contre un faux Pinefeat et une fausse Basilisk (`6_Driver/indi/test.sh`).

**Contrôles qui reposent sur la lecture d'un agent** : les attendus écrits à la main d'après la référence, jamais par
le code testé (`7_Docs/SUITES.md`, « Expected values are written by hand ») ; `PROTOCOL.md` changé dans le même commit
que le code ; les faux objectifs qui déclarent ce qu'ils simplifient ; les démonstrations en lecture ; la preuve, rendue
par chaque ticket de nettoyage, que le code compilé ou ses jetons ne changent pas ; les verdicts des juges.

**Le banc de fuzzing, hors de la CI** (`4_Firmware/sim/fuzz/`, `README.md` ; la campagne : `RAPPORT.txt`).

- *Ce qu'il vérifie.* Un banc gcc qui tire des cas d'une graine, les rejoue à l'identique et réduit ceux qui échouent,
  sous ASan et UBSan. Ses oracles sont des propriétés écrites à la main, jamais calculées par le code testé. F1 (#797) :
  les cibles qu'on appelle seules (la réception, `lens_rx`, `bench_core`, le SHT40, `z` et `:GT#`, le journal, la
  mémoire de reprise), 28 824 000 cas et trois énumérations complètes. F2 (#799) : la SESSION face à un objectif fou
  (trames retardées, perdues, dupliquées, mutées, rejouées d'une session antérieure), 11 600 scénarios. F3 (#801) : des
  lignes USB arbitraires dans ces scénarios, et un harnais qui dépose des commandes arbitraires, 8 000 scénarios,
  149 045 lignes. F4 (#804) : libFuzzer sur les cibles d'octets et la ligne de l'hôte, sur le runner, 70 857 070
  exécutions. (`RAPPORT.txt` § 2, § F2.2, § F3.2, § F4.3.)
- *Ce qu'il a trouvé.* Un défaut à effet, FZ1 : un appui court du bouton, relâché pendant des `0x05` perdus ou courts,
  lu long, réécrit la marque au lieu d'y aller (F2 et F3, § F2.2 ; V1 § FZ1) ; corrigé par #825. Un écart de contrat
  sans effet, FZ2 : une trame non lue efface deux accusés publiés (F1, § 4) ; corrigé par #819. Trois contrats
  internes de `cmd.c` qu'aucune ligne de l'hôte n'atteint, dont une écriture de la flash du 135 d'une valeur que
  l'argument ne nomme pas (F3, § F3.6) ; corrigés par #818. Rien dans la couche HÔTE (§ F3.2) ; aucun défaut de
  l'audit revenu ; F4, aucune trouvaille (§ F4.4). Les 37 cas rangés sont gardés en régression (`cases/`, `pass-…`).
- *Ce qu'il ne couvre pas.* Ce qu'aucun test hôte ne compile (`phy.c`, `host_usb.c`, dont le cadrage USB, recopié à la
  main dans `rogue_host.c`, `sensor_board.c`, `main.c`), les fonctions `static`, le côté électrique et le temps réel de
  la carte ; la file de la PHY simulée tient 1 024 événements, celle de la carte 32 (§ F2.9) ; les cibles de scénario
  ne passent pas sous libFuzzer (§ F4.9). Une réponse différée de l'ancienne session pendant une reprise est jouée,
  mais aucun oracle ne la juge : `PROTOCOL.md` § 6 l'accepte (§ F2.5). **Les campagnes ont jugé le code d'avant M1 à
  M8** (F1 sur `ba4a5b1`, F2 sur `4afa0b1`, F3 sur `6449cd0`, F4 sur `f094fc2` : § 1, § F2.1, § F3.1, § F4.1) ; sur le
  code corrigé, les tickets M ont rejoué les cas rangés et la morsure des oracles qui lient les fichiers touchés (leurs
  messages de commit), aucune campagne nouvelle.
- *Comment il se rejoue.* `bash 4_Firmware/sim/fuzz/fuzz.sh build <sortie>`, puis `replay-all <sortie>` (chaque cas
  rangé deux fois, sorties comparées, verdict attendu), `bite <sortie>` (chaque faute de `faults.txt`, 122 au commit
  `13f5621`, doit être vue par son oracle) ou `campaign <sortie> <cible> <graine> <n>` ; libFuzzer seulement sur le
  runner (`.gitea/workflows/trial-804-libfuzzer.yml`, lancé à la main), le rejeu sous le compilateur de la CI par
  `.gitea/workflows/trial-801-rejeu.yml`. Ni `run.sh`, ni `ci.yml` ne l'appellent (`7_Docs/SUITES.md`, « The fuzzing
  bench is not the suite »). Rejoué pour cette révision au commit `13f5621`, dans le pod (gcc 15.2.0) : `replay-all`,
  37 cas, 0 écart.

**La revue de clôture et ses suites.** Codex a lu, le 2026-10-26, les 68 fichiers de production du commit `f094fc2`,
sans rien exécuter. Sa conclusion : la clôture fonctionnelle n'est pas acquise en l'état ; C01 et C02 sont deux chemins
à corriger avant gel, C03 à C05 des garanties temporelles à décider ; 29 constats, pas 29 défauts (2 à corriger, 3
politiques, 1 mixte, 5 durcissements, 8 simplifications, 9 à conserver, 1 verdict revu) (atelier, `RAPPORT.md`,
§ Conclusion, § Complément atelier). V1 (#813, `4_Firmware/verification/V1-defauts-contrats.md`) et V2 (#814,
`V2-nettoyages.md`) vérifient chaque constat contre le code, sur `5fc392d`, dont le firmware est celui que Codex a lu ;
V1 reproduit C01 et C02 par l'exécution, contre le faux 135 et l'objectif fou (`4_Firmware/sim/fuzz/repro_v1.sh`).
Après les décisions de traitement (atelier, `plans/mitigations-2026-10.md` § 7), M1 à M8
(#825, #818, #819, #830, #833, #822, #823, #824) corrigent les deux défauts et les trois politiques, documentent les
durcissements et font les simplifications ; les autres constats sont gardés, chacun avec sa raison. Le sort de chacun :
annexe B. Chaque nettoyage porte sa preuve : la suite, les mutants réancrés sous la même règle, et, pour ce que seule
la carte compile, l'objet compilé identique dans l'image du job `firmware-build` (V2 § 1 ; les messages des commits M).

**L'hygiène du code.** Les identifiants du code passent en anglais (#837 pour `4_Firmware/`, #838 pour `5_App/`), puis
les commentaires (#843 pour le firmware, #854 et #860 pour la simulation, ses tests et le banc de fuzzing). La norme des
commentaires de `CLAUDE.md` (§ Conventions, Comments : anglais, ce que le code ne dit pas, l'état présent seul, sans
méta de production) est posée par #898, puis appliquée zone par zone : le firmware de production (#899), la simulation
(#907), les tests de session (#901), le reste de `sim/test` (#902), `5_App` (#909), la CI et les scripts du driver
(#910). Chaque passe prouve que, les commentaires retirés, le code est identique jeton pour jeton, aux exceptions que
son ticket nomme (ses messages de commit). Au commit `13f5621`, la passe du banc de fuzzing (#915) n'est pas mergée.

**Démonstrations choisies.**

- **Arrêt puis goto.** Codex reproduit un `0x1C` ancien émis après un goto nouveau, 14873 accusé pour une cible 16623
  (O01-O02). #680 fixe l'ordre des trames (`t_stop_goto_order`). #730 joue l'arrêt et le goto à 167 phases d'un cycle
  VD, jugés sur les trames émises et la position du faux 135 (`test_stop_goto135.c`) : il trouve un défaut que l'audit
  n'avait pas vu, un goto déposé juste après un arrêt jamais exécuté. #787 le corrige : le `0x1D` attend la fin de
  l'arrêt, et chaque cas finit en sa cible (`t_stop_wait_q`).
- **Délais sous retard.** Codex mesure 49, 45, 30 puis 0 ms d'attente au lieu de 50 pour 1 à 50 ms de retard (O04).
  #689 et #691 comptent chaque délai depuis l'action réelle ; `t_lag_audit` rejoue le cas de l'audit, 150 ms sans pas,
  et exige les lignes 50 ms après le rail moteur, BODY_CS 15 ms après les lignes.
- **Donnée inconnue.** Une ouverture hors domaine, une plage inversée, des bornes vides après la marge sont publiées
  inconnues, jamais corrigées (#728 : `t_aperture_domain`, `t_aperture_inverted`, `t_limits_invalid`).
- **Reprise.** Après une perte, la carte revient à la dernière position, même si la perte survient pendant ce retour
  (`t_restore_recovery`, `t_resume_restoring_loss`).
- **Marque rangée.** `ok` seulement après l'écriture ; échec ou échéance de 2 s rendent `er store`
  (#747 : `t_mark_stored`, `t_mark_store_fail`, `t_mark_deadline`).
- **CUSTOM après une émission incertaine (C01).** V1 reproduit un `CUSTOM` terminé par la réponse d'un autre, et une
  flash du faux 135 écrite derrière `er link bus` (V1 § C01). #818 : la PHY dit ce qu'elle a écrit (`E_BUS`, rien ;
  `E_BUS_WRITTEN`, peut-être parti, `include/bsk_phy.h`), et une émission peut-être partie verrouille le canal
  (`er link desync`) comme une échéance (`t_custom_bus_now`, `t_custom_bus_held`, `t_custom_bus` ; `PROTOCOL.md` § 3.1,
  § 6). Les reproductions de V1 tiennent depuis (`4_Firmware/sim/fuzz/README.md`).
- **La réponse de `js` et l'appui interrompu (C02, FZ1).** V1 reproduit un `js` resté sans réponse quand un appui long
  est relâché dans le pas qui relève son résultat ; sur la carte, lu et non exécuté, la ligne USB resterait sourde
  jusqu'au redémarrage (V1 § C02). Le banc de fuzzing trouve un appui de 0,2 à 0,8 s lu de 1 à 3 s, qui réécrit la
  marque (V1 § FZ1). #825 : `js` reçoit toujours sa réponse (`t_mark_c02`) ; un appui dont l'observation est
  interrompue, un `0x05` sans l'offset 64 ou plus de 100 ms entre deux qui le portent, est oublié (`t_btn_lost`). Le
  seuil est mesuré sur `7_Docs/E-Mount/traces/195_samyang.txt`, six périodes du `0x05` (le message du commit).
- **Les politiques de la clôture (C03, C05).** Une cible devenue hors bornes n'est pas émise : au départ différé
  derrière un arrêt, rien ne part ; au renvoi, l'objectif est arrêté par un `0x1C` surveillé ; dans les deux cas, `g`
  rend `stall` (#830 : `t_c03_wait`, `t_c03_resend`, `t_c03_unknown`). L'immobilité exige une preuve continue : une
  lacune de `0x06` de plus de 100 ms remet sa fenêtre de 300 ms à zéro, et le silence ne vaut jamais arrêt (#830 :
  `t_still_gap_home`, `t_still_gap_arrive`, `t_still_gap_stop`).

**Limites connues** (à jour au 2026-11-03, commit `13f5621`) :

| Condition | Conséquence | Traitement | Pourquoi accepté | Depuis `0bff024` |
|---|---|---|---|---|
| FAULT d'un rail | compté et journalisé, rien n'est coupé (`PROTOCOL.md` § 3, `DEBUG`) | coupure décidée, non codée | attend la mesure au banc d'un FAULT tenu (O29) | inchangé : ni le fuzzing, ni V1/V2, ni M1 à M8 n'y touchent |
| Défaut qui fait planter chaque démarrage | redémarrages en boucle par le chien de garde | backlog | décision de l'humain, 2026-10-23 | inchangé |
| Réponse différée du homing (`0x10`) pendant une reprise | peut terminer une requête de son type (`PROTOCOL.md` § 6) | laissé au banc | jugé théorique ; le cas CUSTOM est corrigé (#789) | F2 l'a jouée (un `10 00` d'une session antérieure rejoué par l'objectif fou) ; aucun oracle ne la juge, `PROTOCOL.md` § 6 l'accepte (`RAPPORT.txt` § F2.5) |
| Le 135 s'arrête à quelques pas de la cible (±5) | `f` publie la position où il s'est arrêté | laissé à Ekos | décision de l'humain, 2026-10-23 | inchangé ; une cible devenue hors bornes n'est plus émise (#830, C03) |
| Trois contrats internes sans garde : `vline` (`journal.c:250`), `bsk_txn_held_end` (`txn.c:177`), `session_ack_last` (`session.c:151`) | aucun atteignable | tenus par leurs appelants, sans garde | décision de l'humain, 2026-10-24 : attendre le fuzzing | fuzzing fait, aucun violé : `vline`, inatteignable (la plus longue ligne, 100 octets pour 320 : `RAPPORT.txt` § 3.3) ; `bsk_txn_held_end`, atteint 120 fois en F2 et 181 en F3, toujours à la place 0, sa précondition écrite dans `bsk_txn.h` (#830, C07) ; `session_ack_last`, atteint 112 et 41 fois, jamais sur une file vide (§ F2.4, § F3.3). Aucune décision nouvelle (atelier, `backlog.md`, Fuzzing) |
| B4 (a) : HÔTE prédit l'admission hors `ready`, le refus de CMD n'est pas journalisé | aucune divergence aujourd'hui | ouvert, non tranché | le corriger change le contrat | F3 : jamais vue, sur 8 335 lignes de commande hors `READY` et 12 397 en `READY` (`RAPPORT.txt` § F3.4) |
| Le firmware de `main` n'a jamais tourné sur la carte | comportement réel des correctifs de l'audit, de M1 à M8 et de l'enregistrement non observé | essai de la release v1.0.0 fait sur la carte v1.0 (§ 1) ; l'humain refera l'essai avec le firmware final | pas un choix : en attente de l'essai | essai de v1.0.0 fait le 2026-11-02 ; firmware corrigé pas encore essayé |
| L'USB-C de la carte v1.0 ne fonctionne que dans un sens | retourné, le connecteur ne relie pas l'hôte | à corriger à la prochaine révision de la carte | une limite de la carte, pas du firmware ; sa cause, D+ et D- reliés à A6 et A7 seuls, est une hypothèse tirée du schéma (§ 1) | constatée à l'essai du 2026-11-02 |

## 5. Ce que cela dit de la flotte

Le firmware est produit par **LCARS**, une flotte d'agents **Claude** :

- l'humain décide, et ne code pas ;
- l'architecte cadre chaque ticket : un résultat, des critères vérifiables, un périmètre ;
- le scoper relit chaque brief contre le code et le renvoie si un fait est faux ou si une décision manque ;
- l'engineer code ;
- deux juges jugent chaque livraison : le qualifier, la preuve (les tests mordent-ils ?) ; le reviewer, le livrable
  contre ses critères ;
- Codex audite de l'extérieur.

Chiffres du registre de la flotte, relevés le 2026-10-23 : **351 jugements de brief** par le scoper, 192 acceptés tels
quels, 157 renvoyés (45 %), 2 abandonnés ; **610 verdicts** de livraison sur **182 tickets**. Le producteur ne voit pas
ce registre et ne peut pas les recompter.

Un fait daté : la sonde de pertinence des tests de la flotte n'a pas rendu de verdict pendant la plus grande partie du
projet ; les juges ont mesuré la morsure des tests par les mutants, à la main.

**Portée.** Ce cas montre que, sur un firmware embarqué réel, ce processus a produit un code compréhensible, testable
et corrigeable : un audit externe a trouvé deux défauts prioritaires, chacun a été compris, corrigé et verrouillé par un
test, et le balayage écrit pour la vérification en a trouvé un troisième ; la revue de clôture en a trouvé deux autres
(C01, C02), reproduits par l'exécution puis corrigés, et le banc de fuzzing un défaut à effet (FZ1), corrigé de même. Il
ne montre pas que tout code de ce processus sera fiable. La confiance se fonde sur le code et ses essais, pas sur sa
provenance.

## Annexe A — le sort du registre de Codex

Correspondance de la matière (`plans/rapport-confiance.md` § 6, atelier, commit `0c6111a`). Chaque ticket se vérifie sur
`main` par le message de son merge (`from lcars/issue-<n>-engineer`) ; les tests cités sont dans `4_Firmware/sim/test/`.
« Gardée » : sur la recommandation de l'auditeur lui-même (`audit-basilisk-conclusion-qualifiee.md`, § Observations
conservées), sauf mention.

| Obs. | Objet | Sort | Ticket, preuve |
|---|---|---|---|
| O01-O02 | arrêt ancien après goto nouveau ; succès hors cible | corrigée | #680 (`t_stop_goto_order`, `t_stop_goto_variants`) ; balayage #730 (`test_stop_goto135.c`) ; son constat corrigé par #787 (`t_stop_wait_q`) |
| O03 | arrêt acquitté avant émission | corrigée | #743 (`t_stop_held`, `t_stop_held_host`) |
| O04 | délais raccourcis par un retard | corrigée | #689 (`t_lag_audit`, `t_lag_waits`), #691 (`t_lag_hs_up`, `t_lag_hs_down`) |
| O05-O06 | panne NVS masquée ; erreur prise pour absence | corrigée | #676 (`t_nvs`, `t_restore_store_error`) ; le tri des erreurs de `store.c` joué depuis par `test_store` (#747) |
| O07 | marque annoncée avant écriture | corrigée | #747 (`t_mark_stored`, `t_mark_store_fail`, `t_mark_deadline`) ; un demandeur `js` remplacé avant sa réponse, C02, corrigé par #825 (annexe B) |
| O08-O11 | ouverture et bornes incohérentes publiées | corrigée | #728 (`t_aperture_domain`, `t_ring_domain`, `t_aperture_inverted`, `t_limits_invalid`), complété par #776 (`jg` sur bornes invalides) |
| O12-O13 | réponse ancienne prise pour la nouvelle | corrigée | #783 (`t_custom_late`, `t_custom_desync_kept`, `t_init_not_echo`) ; CUSTOM abandonné par une perte : #789 (`t_custom_lost`) ; après une émission incertaine, C01 : #818 (annexe B) |
| O14 | présence et tête de file inversées sous saturation | corrigée, prouvée en lecture | #738 : démonstration en tête de `bsk_phy_poll` (`phy.c`) ; aucun test, la PHY simulée n'a pas de producteur concurrent |
| O15 | lignes réactivées un instant après une coupure | gardée | fenêtre connue, écrite dans `phy.c` (`lock_held`, `lines_held`) ; aucune impulsion mesurée |
| O16 | sémaphores USB non vérifiés | corrigée, prouvée en lecture | #734 ; `host_usb.c` n'est joué par aucun test hôte |
| O17 | accumulateur du geste non saturé | corrigée | #734 (`t_ring_bound`, `t_ring_bound_rest`) |
| O18 | maintien de `p0` dupliqué | corrigée | #709 (`t_hold_d2`, `t_hold_session`) |
| O19-O20 | reconnaissance du 135 répétée ; deux admissions | corrigée | #763 (mutants de `mutations.txt`, aucun test ajouté) |
| O21 | prédicats répétés | corrigée en partie | #767 (`t_thirds`) ; l'admission prédite par HÔTE reste ouverte : B4 (a), jamais divergente en F3 (§ 4) |
| O22 | deux tables de tiers de diaphragme | corrigée | #767 (`t_thirds`) ; une seule liste depuis #822 (S01, annexe B : C10) |
| O23 | mutations de TXN ouvertes aux appelants | gardée | appelants disjoints aujourd'hui ; leurs préconditions écrites dans `bsk_txn.h` (#830 : C06 à C08) |
| O24 | mesures `pair_late`, `tx_wait_us` partielles | corrigée (documentée) | #738 : `PROTOCOL.md` § 3 (`DEBUG`) et le commentaire de `bsk_phy_send` (`phy.c`) disent ce qui est compté |
| O25 | durée d'un pas non bornée | gardée | aucune panne de l'UART démontrée |
| O26 | famine sous activité PHY soutenue | gardée | charge réelle non établie |
| O27 | génération du journal sur 8 bits | corrigée | #734 (`t_gen_wide`) |
| O28 | rebouclage des numéros | corrigée | #734 (`t_seq_wrap`) |
| O29 | FAULT sans coupure | gardée, décision de l'humain | coupure en attente de la mesure au banc (§ 4) |
| O30 | chien de garde ≠ disponibilité | gardée | limite de conclusion ; voir la boucle de redémarrages (§ 4) |
| O31 | F051 déjà alimenté | gardée | `findings_std.txt`, `stays_powered` ; modèle ou firmware, non arbitré |
| O32 | délai INDI non global | corrigée | #672 (`6_Driver/indi/test/test_driver.py`) |
| O33 | RAM et piles non mesurées sur la cible | gardée | marges lisibles par `DEBUG`, et le tas depuis #841 ; aucune insuffisance établie |
| O34 | suite officielle non jouée par l'auditeur | gardée | limite de l'audit ; la suite tourne en CI |
| O35 | oracles et firmware partagent le codec | gardée | attendus écrits à la main ; oracles sur les sorties observables |
| O36-O42, O44 | points soutenus : sérialisation, publication, convergence, automates, accusés, chemins multiples, bornes mémoire, données distinctes | gardée | résultats positifs de l'audit |
| O43 | tests applicatifs hors firmware | gardée | hors périmètre du firmware |

## Annexe B — le sort de la revue de clôture de Codex

Les 29 constats de `CONSTATS.json` (atelier, `relecture/codex-cloture-2026-10-26/`), avec le classement de Codex :
CORRIGER, POLITIQUE, MIXTE, DURCIR, SIMPLIFIER, CONSERVER, REVOIR (`RAPPORT.md`, § Index complet des décisions). La
vérification est celle de V1 (#813, `4_Firmware/verification/V1-defauts-contrats.md`) ou de V2 (#814,
`4_Firmware/verification/V2-nettoyages.md`), par section ; les identifiants R, S, D et FZ sont les leurs. Chaque ticket
se vérifie sur `main` par le message de son merge (`from lcars/issue-<n>-engineer`) : M1 #825, M2 #818, M3 #819, M4 #830,
M5 #833, M6 #822, M7 #823, M8 #824. Les décisions de traitement sont dans l'atelier, `plans/mitigations-2026-10.md` § 7 ;
les tests cités sont dans `4_Firmware/sim/test/`. « Gardé » : rien ne change, avec la raison donnée.

| Constat | Objet | Codex | Sort | Vérification, ticket, preuve |
|---|---|---|---|---|
| C01 | CUSTOM : un `E_BUS` après l'écriture ne verrouille pas la corrélation | CORRIGER | corrigé | V1 § C01, confirmé par l'exécution ; M2 #818 : `E_BUS_WRITTEN` verrouille comme une échéance (`t_custom_bus_now`, `t_custom_bus_held`, `t_custom_bus`) ; `PROTOCOL.md` § 3.1 et § 6 |
| C02 | marque : un demandeur `js` encore vivant remplacé | CORRIGER | corrigé | V1 § C02, confirmé par l'exécution ; M1 #825 (`t_mark_c02`) |
| C03 | une cible admise ne porte pas la validité de ses bornes | POLITIQUE | corrigé, après décision | V1 § C03 ; M4 #830 : la cible rejugée à chaque émission de son `0x1D` (`t_c03_wait`, `t_c03_wait_unconfirmed`, `t_c03_resend`, `t_c03_unknown`, `t_c03_restore_changed`) ; `PROTOCOL.md` § 2, lignes `f<n>` et `g` |
| C04 | péremption du `0x05` : le bouton et le rôle de la bague survivent | MIXTE | bouton corrigé ; rôle de la bague gardé | V1 § C04 et § FZ1 ; M1 #825 (`t_btn_lost`, `t_05_short_fields`) ; le rôle de la bague garde la politique de `PROTOCOL.md` § 7 |
| C05 | immobilité : une lacune de `0x06` ne remet pas la fenêtre à zéro | POLITIQUE | corrigé, après décision | V1 § C05 ; M4 #830 (`t_still_gap_home`, `t_still_gap_arrive`, `t_still_gap_stop`, `t_still_sparse`) |
| C06 | TXN : réponse lisible séparément de son état | DURCIR | documenté | V2 § C06 ; M4 #830 (`bsk_txn.h`, aucun code changé) |
| C07 | TXN : places retenues et WAIT exposés | DURCIR | documenté | V2 § C07 ; M4 #830 : la précondition de `bsk_txn_held_end` écrite dans `bsk_txn.h` |
| C08 | TXN : constructeurs plus larges que leurs usages | DURCIR | documenté, assertions de compilation | V2 § C08 ; M4 #830 (`init.c`, `session.c` ; le code compilé ne change pas) |
| C09 | état mort et copies dérivables | SIMPLIFIER | corrigé | V2 § C09 (R01, R02, R03, R04, R07) ; M3 #819 (R02), M4 #830 (R01, R03, R04, R07) |
| C10 | une échelle de diaphragmes, deux représentations | SIMPLIFIER | corrigé | V2 § S01 ; M6 #822 : `BSK_APERTURE_THIRDS` (`bsk_session.h`), `t_thirds` |
| C11 | dimensions des noms et du paquet CUSTOM | SIMPLIFIER | corrigé | V2 § S02, § S03, § R08 ; M3 #819 (S02, R08), M2 #818 (S03) |
| C12 | dimensions du journal | SIMPLIFIER | corrigé | V2 § S04, § S05, § S06, § S10, § R09 ; M5 #833 (`include/bsk_flow.h`, `BSK_JOURNAL_LINE`) |
| C13 | échelles PWM et identification du 135 | SIMPLIFIER | corrigé | V2 § S07, § S08, § S09, § S13 ; M7 #823 (S07 à S09, objets compilés identiques), M3 #819 (S13) |
| C14 | commandes et résultats publics aux combinaisons sans sens | DURCIR | corrigé ; `STORE` gardé | V1 § C14, § FZ3 à § FZ5 ; M2 #818 : refus à l'entrée, `E_NOCAP`, `E_LIMIT` (`t_cmd_malformed`) ; `ok && err` de `STORE` jamais produit |
| C15 | statut : une projection, pas une seconde autorité | DURCIR | gardé, documenté | V1 § C15 ; le sens de `CAP_LIMITS_REPORTED` écrit à sa déclaration (#843, `include/bsk_contract.h:40-42`) |
| C16 | état public et étape privée de SESSION | CONSERVER | gardé | V2 § 7, vérifié |
| C17 | verrou de la PHY, le second contrôle | CONSERVER | gardé | V2 § 7, vérifié |
| C18 | présence retenue, fault et génération de réception | CONSERVER | gardé | non échantillonné par V2 (§ 7) ; ses helpers joués par `test_phy` et `fuzz_rx` |
| C19 | validation du flux, contrôles complémentaires | CONSERVER | gardé | V2 § 7, vérifié |
| C20 | préconditions de nom, de nombres et de formats | CONSERVER | gardé | V2 § 7, vérifié ; la capacité d'une ligne publiée par M5 #833 (S10) |
| C21 | copies persistantes : conservation globale retirée | REVOIR | rien à corriger à son titre | V2 § C21 : ses familles traitées dans leurs propres entrées (dont C26 à C29) |
| C22 | NVS et RTC, frontières de validation | CONSERVER | gardé | V2 § 7, vérifié |
| C23 | journal et USB : publication, génération, pertes | CONSERVER | gardé | non échantillonné par V2 (§ 7) : l'ordre mémoire ne se prouve pas en lecture |
| C24 | capteur et LED : validité numérique | CONSERVER | gardé | V2 § 7, vérifié |
| C25 | construction et packaging | CONSERVER | gardé | non échantillonné par V2 (§ 7) : les scripts de build joués par la CI ; la politique d'avertissements écrite une fois, M8 #824 (S12) |
| C26 | LED : le cache du dernier duty | SIMPLIFIER | gardé, décision | V2 § C26 ; le retirer ajouterait 100 appels par seconde au pilote, sans preuve possible hors carte (`plans/mitigations-2026-10.md` § 7) |
| C27 | LED : garder seulement le passé lu | SIMPLIFIER | corrigé | V2 § C27 ; M7 #823 : `d` passe de 208 à 80 octets (`test_led`) |
| C28 | trames périodiques : miroirs métier | SIMPLIFIER | gardé, décision | V2 § C28 : des registres de sortie, un seul écrivain ; leurs constructeurs bornés par C08 (`plans/mitigations-2026-10.md` § 7) |
| C29 | Moonlite : repli sur une position historique | POLITIQUE | gardé, décision de l'humain | V1 § C29 ; clos par l'humain le 2026-10-27 : Moonlite servi tel que tout client existant le parle, sans forme « inconnue » (`plans/mitigations-2026-10.md` § 7) ; `PROTOCOL.md` § 4 inchangé |
