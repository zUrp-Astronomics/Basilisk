# V1 — les défauts et les contrats signalés, vérifiés contre le code

[English](V1-defauts-contrats.md)

**Date** : 2026-10-27
**Dernière révision** : 2026-10-27
**Statut** : actif — la vérification V1 du plan de mitigation de l'atelier (`plans/mitigations-2026-10.md`, phase V) ; aucune
correction : la matière des tickets de la phase M et des décisions de l'humain
**Référencé par** : `4_Firmware/sim/fuzz/repro_v1.c`, `4_Firmware/sim/fuzz/repro_v1.sh`, `4_Firmware/sim/fuzz/README.md`

## 0. Base, méthode, ce qui fait foi

- **Base** : la tête de `main`, `5fc392d`. Le firmware y est celui que Codex a lu :
  `git diff --stat f094fc2 HEAD -- 4_Firmware/components 4_Firmware/include 4_Firmware/main` est vide. Chaque
  `fichier:ligne` ci-dessous a été relu sur cette base ; ceux de Codex tiennent, à une ou deux lignes près quand il
  vise un commentaire au lieu de la ligne de code (dit là où ça compte). Les chemins sont relatifs à `4_Firmware/`, sauf
  `7_Docs/…`.
- **Ce qui fait foi pour un contrat** : `7_Docs/PROTOCOL.md` et les en-têtes du code ; la spec de l'atelier (`spec.md`)
  pour les décisions. Les autres documents de `7_Docs/` sont la version de Codex à l'essai (#811) et ne sont pas cités.
- **Ce qui a été exécuté**, dans le pod (gcc 15.2.0, options de la suite et ASan, UBSan de `run.sh`) :
  - `bash 4_Firmware/sim/fuzz/fuzz.sh construit <sortie>`, puis `rejoue-tout` : 37 cas, 0 écart, chaque verdict celui que
    porte son nom ; puis `rejoue` de chaque cas cité ;
  - `bash 4_Firmware/sim/fuzz/repro_v1.sh <sortie>` : les reproductions de C01 et C02 (§ 3), écrites pour ce rapport,
    jouées deux fois, sorties identiques octet pour octet ;
  - les deux, de même, sur le runner, sous l'image du job `firmware` (ubuntu:24.04, gcc 13.3.0) : run 3236, un essai
    retiré ensuite ; les mêmes verdicts, aux mêmes instants (6107 octets de sortie, deux fois), et 37 cas, 0 écart.
- **Sans matériel**, rien n'est affirmé de l'objectif réel ni de la carte : ce que disent les rejeux, c'est ce que fait
  le firmware face au faux 135 (`sim/lens135.c`), à l'objectif fou (`sim/fuzz/lens_fou.c`) et à la PHY simulée. Ce qui ne
  se conclut qu'avec la carte ou l'objectif est dit « non conclu » dans l'entrée, avec ce qui manque.
- **Le classement « nature » du plan** (§ 2.1) est une hypothèse : chaque entrée FZ la confirme ou l'infirme.

## 1. Le tableau

| Id | Verdict | Effet aujourd'hui | Traitement proposé |
|---|---|---|---|
| FZ1 | **partielle** : le défaut est confirmé, sa cause « lit `o64` sans `have64` » est infirmée | un appui court lu long réécrit la marque (8 cas rejoués) | corriger, la règle de continuité soumise à l'humain |
| FZ2 | confirmée | aucun (démontré par les lecteurs) | soumettre (en-tête ou code) ; avis : le code, une ligne |
| FZ3 | partielle (écrit pour `CMD_HOME`, `CMD_RING_SET`, pas hors de l'énumération) | aucun (aucune ligne de l'hôte) ; une telle commande ferait répondre `ok` | soumettre la forme à l'humain |
| FZ4 | partielle (la précondition est écrite, à un autre endroit) | aucun sur l'objectif ; `refused` monte | soumettre, avec FZ3 |
| FZ5 | confirmée | aucun (aucune ligne de l'hôte) ; atteint, la flash du 135 écrite d'une valeur non nommée | soumettre, avec FZ3 ; avis : refuser avant le rétrécissement |
| C01 | **confirmée par l'exécution** | un `CUSTOM` terminé par la réponse d'un autre ; une flash écrite derrière `er link bus` | corriger (contrat externe : `PROTOCOL.md` § 3.1) |
| C02 | **confirmée par l'exécution** | `js` sans réponse ; la ligne USB sourde jusqu'au redémarrage (lu) | corriger |
| C03 | confirmée (politique) | un `0x1D` émis vers une cible hors des bornes courantes | soumettre à l'humain |
| C04 | partielle : le bouton, une branche de FZ1 ; le rôle de la bague, une politique écrite | — | bouton avec FZ1 ; le reste soumis |
| C05 | confirmée (politique) | l'immobilité jugée sur une fenêtre qui enjambe une lacune de `0x06` | soumettre à l'humain |
| C14 | partielle : trois points sur quatre recoupent FZ3 à FZ5 ; `ok && err` jamais produit | aucun | avec FZ3 à FZ5 ; `STORE` gardé |
| C15 | confirmée (une description, pas un défaut) | aucun | garder, documenter |
| C29 | confirmée (politique documentée, [D26]) | `:GP#` rend une position sans âge | soumettre à l'humain (contrat externe) |
| D1 | confirmée | — | corriger le texte |
| D2 | partielle | — | corriger le texte |
| D3 | confirmée | — | corriger le texte |
| D4 | confirmée | aucun (`cu.wait` faux hors de READY) | corriger le texte |
| D5 | confirmée | — | corriger le texte |
| D6 | confirmée | — | corriger le texte |
| D7 | confirmée | — | corriger le texte |
| D8 | confirmée | — | corriger le texte |
| D9 | confirmée | — | corriger le texte, garder la garde |

## 2. Le fuzzing : FZ1 à FZ5

### FZ1 — un appui court relâché pendant des `0x05` perdus ou courts est lu long

**Verdict : partielle.** Le défaut à effet est confirmé ; le mécanisme du titre (« `mark_button` lit `o64` sans
`have64` ») n'en est la cause d'aucun des cas rangés.

**Le rejeu.** Les 33 cas P8 de `sim/fuzz/cas/` (`session/` 20, `hote/` 11, `commande/` 2), rejoués un à un
(`fuzz.sh rejoue`), rendent leur verdict. Les 8 cas `P8-appui-*` sont le défaut à effet : un appui réel de 0,20 à 0,81 s,
lu de 1,02 à 3,13 s, réécrit la marque à la position courante au lieu d'y aller (PROTOCOL.md § 2, ligne `j` : « décidé au
relâchement : < 1 s = `jg`, 1 à 4 s = `js` »). Les 25 cas `P8-have64-*` sont des écritures qui suivent un appui réel de
1 à 4 s (l'oracle `appui`, jugé avant, ne mord pas) : l'oracle `have64` y signale une observation interrompue, pas un
effet faux.

**Pourquoi la cause du titre est infirmée.** Dans les 33 rejeux, le `0x05` qui porte le relâchement fait 97 octets (la
ligne `bouton lu relâché (0x05 de 97 octets)`). `lens_rx_frame` pose `have64` et `o64` sur tout `0x05` de plus de 65
octets (`components/session/lens_rx.c:67-70`), avant que `cmd_button` ne lise le bouton dans la même trame
(`components/session/session.c:566`, puis `:577`). À chaque décision, `have64` est donc vrai et `o64` frais : une garde
`have64` dans `mark_button` ne change aucun des 33 verdicts.

**La cause.** `mark_button` (`components/session/mark.c:250-264`) mesure le temps entre deux observations du bit 3 de
l'offset 64, et rien ne lui dit que l'observation a été continue entre les deux. Trois branches, comptées sur les cas
rangés (la règle de l'objectif fou et la durée de la lacune, lues dans chaque rejeu) :

| Branche | Ce que voit la carte | `appui` | `have64` |
|---|---|---|---|
| (i) des `0x05` perdus, moins de `lost_ms` (2 s) | aucune péremption ; `mark_button` n'est pas appelé pendant la lacune ; le relâchement daté à la reprise | 5 (`g3036-55` 1,23 s, `g831-102` 1,00 s, `g833-334` 0,77 s, `g834-143` 0,94 s, `g107-68` 1,89 s) | 0 |
| (ii) des `0x05` lus sans l'offset 64 (29 à 65 octets) | lus (`lens_rx.c:56-70`), ils réarment la perte (`session.c:569-570`) ; `have64` reste vrai, il dit « reçu dans la session » (`lens_rx.h:24-25`), et `o64` garde l'appui | 2 (`g103-16`, `g108-543`) | 18 |
| (iii) des `0x05` perdus, `lost_ms` ou plus | la péremption retire `have64` (`session.c:451-453`, `lens_rx.c:118`) mais garde `o64`, `k.pressed` et `k.t_press` (`mark.c:41-43`) ; la reprise est un `0x05` complet | 1 (`g110-206`, 3,09 s) | 7 |

**Le contrat aujourd'hui.** `components/session/lens_rx.h:76-77` : « o64 n'est lu que derrière have64 » — faux,
`mark.c:253` le lit sans lui ; mais l'écart n'a pas d'effet dans les cas rangés (ci-dessus). `lens_rx.h:26-27` : `o64` est
« celui du dernier 0x05 qui le porte », une dernière observation, pas l'état courant du bouton. `mark.c:248-249` : « Tout
se décide au relâchement ». PROTOCOL.md § 2, ligne `j` : les seuils de 1 s et 4 s, sans rien sur la continuité.

**La nature supposée** (« défaut réel, effet sur l'utilisateur ») : confirmée pour l'effet ; le mécanisme est à corriger
dans le plan (§ 2.1 et le backlog, « mark_button lit o64 sans have64 »).

**Non conclu sans matériel.** Les captures réelles citées par Codex (842 `0x05` du 135, tous de 97 octets) ne montrent
aucune occurrence de la branche (ii). Les branches (i) et (iii) demandent des `0x05` perdus d'affilée pendant que le
`0x06` passe (0,77 s au moins dans les cas rangés) : leur fréquence sur la carte n'est pas connue.

**La preuve à exiger.** Les 8 cas `P8-appui-*` rejoués `VERDICT passe` ; les 25 cas `P8-have64-*` rejoués selon la règle
décidée (passe, ou l'oracle `have64` réécrit pour la règle, dans le même ticket) ; et dans la suite, un scénario écrit à
la main par branche (i), (ii), (iii) : un appui de 0,2 s relâché dans la lacune n'écrit rien dans la NVS
(`g_store_sim.writes` inchangé), et ce que fait la carte à la place, selon la règle.

**Traitement proposé : corriger** (décidé par l'humain le 2026-10-25), **la règle soumise à l'humain** : ce qui rompt la
continuité d'un appui. Une garde `have64` ne corrige rien. Il faut une règle qui couvre les trois branches : par exemple,
tout intervalle entre deux `0x05` qui portent l'offset 64 plus long qu'un seuil, ou tout `0x05` lu sans lui, fait oublier
l'appui en cours. Le seuil, et ce que devient l'appui oublié, sont à décider.

### FZ2 — `lens_rx_frame` efface `ack1d`/`ack1c` avant de savoir si la trame est lue

**Verdict : confirmée.** `components/session/lens_rx.c:54` remet `ack1d` et `ack1c` à faux pour toute trame, puis
`:56` rend 0 sans rien lire pour un `0x05` ou un `0x06` avant la boucle ou trop court. Rejoué
(`cas/lens_rx/P4-avant_boucle-g6-69.bin`) : `op 2` un `0x06` de 129 octets qui porte un accusé 1D, `op 3` un `0x06`
d'un octet, non lu, rendu 0 : `ack1d 1 -> 0`.

**Le contrat aujourd'hui.** `lens_rx.h:67-70` : un `0x05` ou un `0x06` qui n'est pas lu « n'est pas reçu : il ne réarme
pas la perte et ne fait rien rejouer de ce que la SESSION en lit » ; `lens_rx.h:42-43` : `ack1d`, « la dernière trame
reçue portait un accusé 1D ». **L'écart** : une trame « pas reçue » change deux champs publiés. Pour une trame d'un autre
type (une `0x40`, un `0x0A`), l'effacement est conforme à l'en-tête : elle est reçue et ne porte pas d'accusé.

**Sans effet, démontré par les lecteurs.** Les deux seuls lecteurs sont `components/session/motion.c:268` (`stopped`) et
`:275` (`mv_frame`), tous deux dans `motion_frame`, qui rend tout de suite pour un type autre que `0x05` ou `0x06`
(`motion.c:274`) ; or une trame non lue rend 0 (`lens_rx.c:56`), passé tel quel à `motion_frame` (`session.c:576`). Et
chaque `0x05` ou `0x06` lu efface puis réécrit les deux champs avant tout lecteur (`lens_rx.c:54`, `:88-91`).

**La nature supposée** (« écart entre le contrat et le code, sans effet observé ») : confirmée.

**La preuve à exiger.** Le comportement de la carte est inchangé dans les deux options : la suite verte, et les fautes
6 à 10 de `sim/fuzz/fautes.txt` (`fuzz.sh mord <sortie> fuzz_lens_rx`) mordent encore. Puis, selon l'option :
- le code (l'effacement déplacé après la ligne 56) : `cas/lens_rx/P4-avant_boucle-g6-69.bin` rejoué `VERDICT passe`,
  l'entrée `lens_rx` retirée de `CONNUS` dans `sim/fuzz/fuzz.c:103` (sinon libFuzzer compterait un échec qui n'existe
  plus) ;
- l'en-tête (l'exception écrite) : l'oracle `avant_boucle` de `sim/fuzz/fuzz_lens_rx.c:153` réécrit pour le nouveau
  contrat, dans le même ticket, et le cas rejoué `passe`.

**Traitement proposé : soumettre à l'humain** (plan § 6.2). Avis : le code. C'est une ligne déplacée, l'en-tête reste vrai
sans exception, et l'oracle du banc n'a pas à changer.

### FZ3 — une commande hors de l'énumération ne reçoit aucun accusé

**Verdict : partielle.** Le fait est confirmé. Le contrat est écrit pour une partie des cas, pas pour les autres.

- **Le code.** `components/session/cmd.c:290-291` : `default: break;`, sans accusé, pour `CMD_HOME`, `CMD_RING_SET` et
  toute valeur hors de l'énumération. Mais `cmd.c:252-254` rend `E_BUSY` à la même commande quand un mouvement ou un
  `CUSTOM` est en vol : l'issue dépend de l'état. Rejoué (`cas/commande/ACCUSE-premier-g3001-7.bin`) : le faux 135, la
  session en OFF, l'op 255, aucun accusé.
- **Le contrat aujourd'hui.** `include/bsk_session.h:83-84` : la commande « rend ses accusés […] : ACK_REJECTED seul […],
  ou ACK_ACCEPTED puis […] » ; `:103` : « CMD_HOME et CMD_RING_SET ne sont jamais déposées (aucune ligne de HOTE) : sans
  accusé ». Rien sur une valeur hors de l'énumération. L'appelant, `components/host/host.c:177-178` : « La session en
  dépose un pour chaque commande que HOTE dépose, dans l'appel […] : il est toujours lu ».
- **L'écart.** Sans accusé, `deposit` (`host.c:181-191`) garde `first` à zéro, soit `{seq 0, ACK_ACCEPTED, E_OK}`
  (`include/bsk_contract.h:114`, `ACK_ACCEPTED` vaut 0), et `command` répond `ok` (`host.c:210-211`) à une commande que
  personne n'a servie. **Aucune ligne de l'hôte n'y mène** : les dépôts de `host.c` (`:348`, `:404`, `:409`, `:423`,
  `:427`, `:441`, `:462`, `:464`, `:628`, `:734`, `:821`, `:825`) ne portent que des op servies.

**La nature supposée** (« contrat interne non écrit ») : à moitié. Le contrat est écrit pour `CMD_HOME` et `CMD_RING_SET`,
pas pour les valeurs hors de l'énumération ; et la dépendance à l'état n'est écrite nulle part.

**La preuve à exiger**, selon la forme décidée :
- contrat seul (`bsk_session.h`) : une correction de texte (la preuve mécanique que seuls des commentaires changent,
  la méthode de #806), et `fuzz_commande` qui ne tire plus d'op hors du contrat, ou son oracle `ACCUSE premier` qui les
  exempte, dans le même ticket ;
- assertion bruyante : `cas/commande/ACCUSE-premier-g3001-7.bin` rejoué, son issue devient l'arrêt voulu (P1), dit dans
  le rapport du banc ; la suite verte.

**Traitement proposé : soumettre à l'humain** (plan § 6.3 ; une garde silencieuse est exclue, R1). Ce qu'il coûte de
garder tel quel : la réponse `ok` mensongère de HOTE le jour où une ligne déposerait une telle op.

### FZ4 — l'`arg` de `CMD_LENS_CUSTOM` n'est pas vérifié ; `bench_core` refuse et compte

**Verdict : partielle.** Le fait est confirmé ; le contrat est écrit, à deux endroits qui se complètent sans se citer.

- **Le code.** `cmd.c:189-191` pose `0x38` et `(uint8_t)(0x30 + c->arg)` pour tout `arg >= 0`, sans vérification ;
  `components/bench_core/bench_core.c:58-63` refuse l'octet dont `v = d - 0x30` a un quartet au-dessus de 2. Rejoué
  (`cas/commande/P5-refus-g3001-11.bin`) : `arg` 1494328333, `'P' 0x38 0x3D` refusée, rien d'émis,
  `bsk_bench_refused()` à 1, la commande refusée `E_FORBIDDEN`.
- **Le contrat aujourd'hui.** `include/bsk_contract.h:68-73`, la précondition : « arg < 0 : la lire ; sinon l'écrire,
  arg = haut << 4 | bas, […] chaque position 0, 1 ou 2 » ; `cmd.c:171-172` : « La valeur n'est pas vérifiée ici :
  bench_core vérifie l'octet émis et refuse ce que le 135 n'écrirait pas » ; PROTOCOL.md § 3.1 : « `er refused` (refusé
  par `bench_core` : jamais pour une commande bien formée) ».
- **L'écart.** Avec un `arg` hors de la précondition, `refused` de `DEBUG` et la ligne `* refused` disent qu'une trame
  interdite a été tentée, ce qui est exact. Aucune ligne de l'hôte n'y mène : `host.c:720-724` ne dépose que -1, ou
  `h << 4 | b` avec `h` et `b` de 0 à 2.

**La nature supposée** (« contrat interne non écrit ») : infirmée en partie. La précondition est écrite dans
`bsk_contract.h`, et `cmd.c` dit qu'elle n'est pas vérifiée ; ce qui manque, c'est le lien entre les deux.

**La preuve à exiger** et **le traitement proposé** : ceux de FZ3, dans la même décision ; `cas/commande/P5-refus-g3001-11.bin`
selon la forme décidée.

### FZ5 — le même `arg`, tronqué, retombe dans la liste ; `0x30 + arg` en `int`

**Verdict : confirmée**, les deux points.

- **La troncature, rejouée** (`cas/commande/P5-ecriture-g3004-38.bin`) : `arg` 20000, l'octet `(uint8_t)(0x30 + 20000)` =
  `0x50`, soit `v = 0x20` : `bench_core` l'admet (`bench_core.c:63`) et `'P' 0x38 0x50` part, la configuration WRITE 20.
  `bench_core` juge l'octet émis, comme son en-tête le dit (`bench_core.c:47-50`) : il ne peut pas savoir que l'`arg` en
  nommait un autre.
- **Le débordement, lu** (`cmd.c:191`) : `0x30 + c->arg` est une addition en `int` ; pour `arg > INT32_MAX - 0x30`, elle
  déborde, un comportement indéfini. UBSan ne le voit pas sous gcc (RAPPORT.txt § F3.6 : un cas écrit à la main,
  `arg` INT32_MAX, rend P5 refus sans erreur d'UBSan) : c'est une lecture, pas un résultat d'exécution.
- **Le contrat aujourd'hui** : celui de FZ4. **L'écart** : un `arg` hors de la précondition peut désigner, après
  rétrécissement, une autre configuration admise.

**La nature supposée** (« contrat interne non écrit ; aucune ligne de l'hôte n'y mène ») : confirmée pour le chemin
(`host.c:720-724`). Mais c'est le seul chemin de la carte vers la flash d'un objectif, l'exception de `CLAUDE.md`
(§ Interdits) : au critère d'irréversibilité, une écriture que la commande ne nomme pas pèse plus que la réponse
mensongère de FZ3.

**La preuve à exiger.** `cas/commande/P5-ecriture-g3004-38.bin` rejoué `VERDICT passe` (aucun `'P' 0x38` d'un octet
autre que celui de l'`arg`), et, dans la suite, `CMD_LENS_CUSTOM` d'`arg` 20000 et INT32_MAX : rien d'émis
(`--wrap=bsk_phy_send`, comme `test_session135`).

**Traitement proposé : soumettre à l'humain**, avec FZ3. Avis : vérifier l'`arg` dans `cmd.c` avant le rétrécissement, ou
une assertion bruyante : pas seulement le contrat écrit.

## 3. La passe de clôture de Codex : C01 à C05, C14, C15, C29

### C01 — CUSTOM : un `E_BUS` après l'écriture ne verrouille pas `cu.desync`

**Verdict : confirmée par l'exécution.**

**La reproduction.** `bash 4_Firmware/sim/fuzz/repro_v1.sh <sortie> c01-immediat` (et `c01-retenu`, `c01-temoin`,
`c01-ecriture`). La propriété est écrite à la main en tête de `sim/fuzz/repro_v1.c` : un `CUSTOM` n'est jamais terminé par
la réponse d'un `CUSTOM` d'avant. Le faux 135 rend une réponse par requête `0x40`, dans l'ordre, et le banc compte les
deux. L'E_BUS après l'écriture est l'enveloppe de `bsk_phy_send` : la trame passe à la PHY simulée (l'objectif la reçoit),
puis E_BUS est rendu. La réponse de A est retardée de 40 ms par l'objectif fou.

```
c01-immediat : A = CUSTOM READ, émise tout de suite, E_BUS rendu après l'écriture
t=5011856 requête 0x40 n°1 émise : 40 50 FA 00 ; puis E_BUS rendu
t=5011856 « CUSTOM READ » -> « er link bus »
t=5074856 requête 0x40 n°2 émise : 40 50 FA 00              (B, accepté : rien n'est verrouillé)
t=5114777 réponse 0x40 n°1 reçue : 40 50 FA
t=5114777 « CUSTOM READ » -> « ok 00 00 00 00 00 00 00 10 … » (39 921 µs après la ligne)
t=5130599 réponse 0x40 n°2 reçue : 40 50 FA                 (la sienne, sans demandeur)
VERDICT c01-immediat DEFAUT
c01-retenu   : A demandée entre le 0x03 et le 0x04, retenue, émise derrière le 0x04, E_BUS : « er link bus » (FAILED),
               puis la même chose : VERDICT c01-retenu DEFAUT
c01-temoin   : A sans E_BUS : B terminé par la réponse n°2, la sienne : TEMOIN TIENT
c01-ecriture : CUSTOM WRITE 21, E_BUS après l'écriture : « er link bus », et le faux 135 a rangé 0x21 dans sa flash
```

**Le code.** `cu.desync` n'est posé que sur `E_TIMEOUT` (`components/session/cmd.c:219`) et sur l'oubli d'un `CUSTOM`
encore `WAIT` (`cmd.c:239`). Le chemin immédiat refuse A (`cmd.c:193-196`, commenté « E_FORBIDDEN, E_BUS : rien
d'émis ») ; le chemin retenu le termine FAILED (`components/txn/txn.c:142`, `request_out` `:103-115`, puis
`cmd.c:218-220`). Sur la carte, `bsk_phy_send` rend E_BUS en deux cas : la trame d'avant pas finie, et rien n'est écrit
(`components/phy/phy.c:541-544`) ; ou les octets écrits par `uart_write_bytes`, puis `uart_wait_tx_done` en échec
(`phy.c:550-557`). Dans le second cas, la trame a pu partir.

**Le contrat aujourd'hui.** PROTOCOL.md § 6 : une requête « se termine par sa réponse, par son échéance, ou par son
émission ratée » ; § 3.1 : « `er link bus` (l'émission ratée) », et le refus `er link desync` seulement après
`er link timeout` ou un `er link aborted` de perte ; `include/bsk_txn.h:43-44` : « Seule son émission ratée la termine
avant (E_BUS, E_FORBIDDEN) » ; `include/bsk_session.h:100-102` : le refus `E_DESYNC` seulement « après une échéance ».
**L'écart, interne au code** : `txn.c:264-266` et `bsk_txn.h:127-128` tiennent déjà un `0x04` raté en E_BUS pour
« peut-être parti » ; une requête ratée de la même façon est tenue pour non émise.

**Non conclu sans matériel.** (1) La fréquence d'un `uart_wait_tx_done` en échec après l'écriture : une attente de
100 ms pour une trame de quelques millisecondes ; `tx_timeout` de `DEBUG` la compte, et aucun relevé n'est dans le
dépôt. (2) Le 135 réel : le faux n'a qu'un tampon de réponse (`sim/lens135.c:780-865`, `h40` et `reply40_task`), et
deux requêtes à moins de 50 ms n'y donnent qu'une réponse ; ce que fait le vrai n'est pas établi. Le retard réel d'une réponse n'a pas de borne établie (PROTOCOL.md § 6).

**La preuve à exiger.** `repro_v1.sh <sortie> c01-immediat` et `c01-retenu` rendent `TIENT` (B refusé `er link desync`,
ou terminé par sa propre réponse), `c01-temoin` reste `TIENT`. Dans la suite, un scénario écrit à la main : l'E_BUS après
l'écriture, puis un second `CUSTOM READ`, refusé ou servi par sa propre réponse. Et les contrôles de Codex : l'échec avant
l'écriture, après, retenu puis raté, la réponse tardive de A pendant B, le refus de `bench_core` et `E_ABORTED` avant
émission. **La PHY simulée ne distingue pas** les deux E_BUS (`sim/phy_sim.c:316-319` n'émet rien) : si la correction les
distingue, le ticket donne au banc l'E_BUS « écrit » (l'enveloppe de `repro_v1.c` en est le modèle).

**Traitement proposé : corriger.** C'est un changement de contrat externe : `PROTOCOL.md` § 3.1 change dans le même commit
(`er link desync` aussi après `er link bus`, ou ce qui le remplace). Le choix entre le verrou sur tout E_BUS (la clôture
minimale de Codex : un `0x40` refusé avant l'écriture verrouille aussi) et la distinction NOT_SENT / MAY_HAVE_SENT dans
le résultat de la PHY revient à l'humain. Le constat `c01-ecriture` (une flash écrite derrière une réponse qui dit
« émission ratée ») va au même ticket : le texte de `er link bus` est faux dans ce cas.

### C02 — la marque : un résultat consommé et un demandeur encore vivant, remplacés

**Verdict : confirmée par l'exécution.**

**La reproduction.** `bash 4_Firmware/sim/fuzz/repro_v1.sh <sortie> c02-focale` (et `c02-perte`, `c02-temoin`). La
propriété, en tête de `repro_v1.c` : `js` répond au plus 2 s après sa ligne, plus 100 ms. Le magasin retient ses opérations
(`store_sim`, `hold`) comme sa tâche sur la carte ; le résultat de l'écriture de `js` est rendu juste avant le `0x05` du
relâchement.

```
c02-focale : le bouton enfoncé à 5,0 s ; « js » à 5,5 s : BSK_HOST_LATER ; le bouton relâché à 6,5 s
t=6503244 ce 0x05 (97 octets, bouton relâché) porte la focale 1550 au lieu de 1350
t=6503244 le magasin rend ses opérations retenues, juste avant ce 0x05
bilan : 2 écritures déposées ; l'accusé final de `js` (seq 1) : aucun ; `js` toujours sans réponse
VERDICT c02-focale DEFAUT : `js` sans réponse 30 s après sa ligne
c02-perte  : le flux 0x05 perdu 2,2 s, le 0x06 vivant ; « js » pendant la perte ; le relâchement au premier 0x05 repris :
             VERDICT c02-perte DEFAUT (le même)
c02-temoin : « js » sans bouton : « ok » : TEMOIN TIENT
```

**Le chemin, dans le code.** Dans `on_frame` (`components/session/session.c:564-578`) : `mark_frame` voit la clé changer
(`components/session/mark.c:191-195`) et appelle `mark_poll`, qui relève le résultat de `js` : `w.wait` faux, `w.done` vrai
(`mark.c:141-143`). Puis `cmd_button` (`session.c:577`) traite le relâchement long : `mark_set` ne regarde que `w.wait`
(`mark.c:211`), `write` efface `w.done` (`mark.c:154`), et `mark_fly` remplace `mk.seq` et `mk.board` (`cmd.c:110-117`).
L'accusé final de `js` n'est jamais déposé. Le `cmd_mark_poll` de fin de pas (`session.c:680`) arrive trop tard.
- La fenêtre est plus large que le scénario de Codex : tout `mark_poll` appelé par `mark_frame` relève le résultat (une
  réponse au `0x08` reçue en READY change aussi la clé : `lens_rx.c:92-93`, `mark.c:190`), et un relâchement long traité
  **dans le même pas**, avant la fin du pas, prend la place. Seul l'appui long le peut : une ligne de l'hôte n'est servie
  qu'après le pas, quand `cmd_mark_poll` a vidé le résultat.
- Sur le 135, dont la focale ne change pas, la clé change par la péremption du `0x05` (`session.c:451-453` : la clé
  devient "") et par sa reprise (`c02-perte`).

**L'effet sur la carte** (lu, non exécuté : `host_usb.c` n'est pas compilé sur l'hôte). `bsk_host_later` rend
`BSK_HOST_LATER` sans fin (`host.c:865`). La tâche USB attend la réponse sans limite (`components/host/host_usb.c:110`,
`portMAX_DELAY`) et `bsk_host_usb_service` ne prend aucune autre ligne (`host_usb.c:211-222`). Le chien de garde ne la
surveille pas (`host_usb.c:40-44`), et ce choix repose justement sur la borne de l'attente. **La ligne USB reste sourde
jusqu'au redémarrage de la carte** ; la SESSION continue.

**Le contrat aujourd'hui.** PROTOCOL.md § 2, ligne `j` : « `js` et `jx` répondent quand l'écriture en NVS est finie,
2 s au plus après la ligne », et « `er busy` pendant l'écriture d'un autre geste (`js`, `jx`, l'appui long) » ;
`include/bsk_host.h:55-57` : « L'attente est bornée : la session finit toujours la commande » ;
`include/bsk_session.h:89-94` ; `cmd.c:43-46` : « Un seul : mark.c refuse un geste tant que l'écriture du précédent
attend son résultat » ; `mark.c:53-55` : « Un geste à la fois : chaque résultat d'écriture est donc le sien ». **L'écart** :
« attend son résultat » est jugé sur `w.wait`, que `mark_poll` éteint avant que le demandeur (`mk`) ait reçu le résultat.

**La preuve à exiger.** `repro_v1.sh <sortie> c02-focale` et `c02-perte` rendent `TIENT`, `c02-temoin` reste `TIENT`. Dans
la suite, le scénario écrit à la main (le magasin retenu, la clé changée et le relâchement long dans le même pas) : `js`
répond `ok`, et l'appui long est refusé `er busy` (sa ligne `* btn`). Puis les contrôles de Codex : l'échéance ne
cancelle pas le STORE ; un succès tardif met à jour la bonne clé et les compteurs sans second accusé ; aucun résultat
disponible n'est écrasé ; l'appui suivant redevient possible après le drainage ; les clés A→B→A, le résultat immédiat, la
sortie de READY. **Le piège que Codex nomme** : ajouter seulement `w.done` à la garde de `mark_set` bloquerait les
écritures suivantes après une échéance (`cmd_mark_poll` ne draine plus quand `mk.wait` est faux, `cmd.c:123`).

**Traitement proposé : corriger** (M1, avec FZ1).

### C03 — une cible admise ne porte pas la validité de ses bornes

**Verdict : confirmée** (une politique, pas une violation du contrat écrit).

- **Ce que fait le code.** `motion_admit` juge la cible contre les bornes du dernier `0x06`, une fois, au dépôt
  (`components/session/motion.c:195-199`, `:205`) ; `mv_start` la garde dans `m.target` (`motion.c:132`). Ni le départ
  différé derrière la surveillance d'un arrêt (`stop_end` -> `mv_send(m.target)`, `motion.c:115-119`, `:103-112`), ni les
  renvois du `0x1D` (`motion.c:313-317`) ne la rejugent. Le retour à la marque, lui, abandonne si les bornes ou la clé
  changent (`components/session/restore.c:152-162`).
- **Ce qu'en disent les textes.** PROTOCOL.md § 2, ligne `f<n>` : `er range limits` « refusée avant émission » ; demandé
  pendant un arrêt, « accepté […] mais son `0x1D` ne part qu'à la fin de cet arrêt […] 4,5 s au plus après le premier » ;
  § 7 : les bornes « s'appliquent à tout goto ». Le code s'engage au-delà, dans un commentaire : `motion.c:145-146`,
  « une cible que l'objectif bornerait n'est pas émise (bornes du 0x06 resserrées) » ; et la marge de 5 pas, une
  décision de l'humain, existe pour « ne jamais atteindre la butée » (`lens_rx.c:21-23`). La spec : [D66], `ARRIVED` est
  l'immobilité, sans tolérance sur la position.
- **Le scénario** (Codex, relu) : bornes [100, 1000] ; `f900` accepté pendant la surveillance d'un `q` ; un `0x06`
  publie [100, 800] ; l'arrêt confirmé, `stop_end` émet le `0x1D` vers 900. L'objectif borne la cible ; la carte conclut
  `ARRIVED` à l'immobilité (`motion.c:161-162`), et `g` rend `ok` hors de la cible.
- **Non conclu sans matériel** : qu'un objectif change ses bornes publiées en cours de session. Un limiteur du 135 est
  connu (`7_Docs/E-Mount/samyang.md` § 4.3), mais son effet sur les offsets 7-10 du `0x06` n'est pas établi ; le faux
  135 ne le modélise pas (`sim/lens135.c`, S7).

**La preuve à exiger** (si la politique change). Un scénario écrit à la main dans la suite : les bornes du `0x06`
resserrées pendant l'attente du départ, puis entre deux renvois ; la cible devenue hors bornes n'est pas émise, et
l'issue du goto suit la règle décidée. Le faux 135 ne change pas ses bornes : l'objectif fou le fait (`FOU_CHAMP` sur les
offsets 8-11 du message `0x06`).

**Traitement proposé : soumettre à l'humain.** La recommandation de Codex : refuser ou abandonner une cible devenue
inadmissible avant son émission, et décider à part du sort d'un mouvement déjà parti. Ce que coûte le statu quo : le
commentaire de `motion.c:145-146` est faux dans ce cas, et la marge de la butée n'est plus garantie. Si la politique
« admission seule » est gardée, ce commentaire est à corriger.

### C04 — la péremption du `0x05` : le bouton et le rôle de la bague survivent

**Verdict : partielle.**

- **Le bouton : confirmé, c'est la branche (iii) de FZ1.** `lens_rx_stale(0x05)` retire `have64` et garde `o64`
  (`lens_rx.c:117-121`) ; `mark_forget` n'est pas appelé à la péremption, et `k.pressed`, `k.t_press` survivent
  (`mark.c:41-43`) ; `mark_button` lit `o64` sans `have64` (`mark.c:253`).
- **Même racine que FZ1 ?** Oui pour la racine : une durée d'appui mesurée à travers une observation interrompue. Mais
  la péremption n'est qu'une des trois formes de cette interruption, et elle ne couvre que 1 cas `appui` sur 8
  (`g110-206`) et 7 cas `have64` sur 25. Le remède de Codex (oublier l'appui à la péremption) laisse les branches (i)
  (lacunes de moins de 2 s, 5 cas `appui`) et (ii) (`0x05` courts, `have64` collant, 2 cas `appui`). **FZ1 ne se corrige
  pas par C04 seul** : la règle de FZ1 doit couvrir les trois branches.
- **« Des `0x05` courts réguliers maintiennent `t05` frais sans actualiser `o62`/`o64` »** : confirmé
  (`lens_rx.c:56-70`, `session.c:569-570`). Le même effet touche `oss` de `t` (`session.c:730`, gardé par `have64`, que les
  `0x05` courts ne retirent pas) et `mf` (`session.c:729`, `o62` remis à 0 seulement à la péremption, `lens_rx.c:120`).
- **Le rôle de la bague : une politique écrite.** `ring_frame` ne change le rôle que si `have62` (`ring.c:187`) ; il
  survit à la péremption. PROTOCOL.md § 7 : « Le rôle de la bague (`ring`) et l'ouverture qu'elle publie restent les
  derniers ». Le code tient le contrat ; c'est la politique elle-même que Codex questionne.
- **`have66` gardé à la péremption** : confirmé (`lens_rx.c:118` ne le retire pas). Un seul lecteur, le journal de la
  bague (`ring.c:186`), qui ne dit qu'un changement : `lens_rx.h:77-78` le dit et le justifie.

**La preuve à exiger.** Pour le bouton : celle de FZ1. Pour le rôle de la bague, si la politique change : un scénario
écrit à la main, un `0x05` court après la péremption, avec le rôle connu puis inconnu ; et PROTOCOL.md § 7 dans le même
commit.

**Traitement proposé.** Le bouton : corriger, avec FZ1 (M1). Le rôle de la bague, `oss` et `mf` après des `0x05` courts :
soumettre à l'humain, avec ce fait : sur les captures, aucun `0x05` court n'a été vu.

### C05 — l'immobilité : une lacune de `0x06` ne remet pas la fenêtre à zéro

**Verdict : confirmée** (une politique).

- **Ce que fait le code.** `still` rend faux sans `have06`, sans toucher au suivi (`components/session/still.c:18`) ; la
  fenêtre (`w->t`, `w->rx06`) n'est remise qu'à un changement de position ou à un octet de mouvement non nul
  (`still.c:19-23`). Elle est vraie au-delà de 300 ms **et** de dix `0x06` depuis son début (`still.c:24`). Une lacune
  de `0x06` de moins de 2 s ne retire même pas `have06` : `still` continue sur la dernière position, et le compte des
  `0x06` attend leur retour. L'absence de `0x05` donne `move` = 0 (`lens_rx.c:119`, `:60` pour un `0x05` de moins de
  62 octets), indistincte d'un octet de mouvement nul.
- **Ses trois usages** : le homing de démarrage (`session.c:363`, `:439`), l'arrivée (`motion.c:155`, `:161`),
  l'arrêt surveillé (`motion.c:268`).
- **Ce qu'en disent les textes.** La spec, [D66] : « l'immobilité constatée […] au critère de la v1 : même position au
  0x06, octet de mouvement du 0x05 nul, 300 ms et dix 0x06 » ; `still.h:5-7` : « depuis plus de 300 ms et sur au moins
  dix 0x06 ». Ni l'un ni l'autre ne dit si les 300 ms doivent être observées sans interruption. PROTOCOL.md ne donne pas
  le critère.
- **Le scénario** (Codex, relu) : une fenêtre ouverte avant une lacune de `0x06` ; au retour, à la même position, il suffit
  des `0x06` qui manquent au compte de dix depuis le début de la fenêtre (Codex en compte dix, au pis), alors que moins
  de 300 ms se sont écoulées depuis la reprise : la durée est comptée depuis le début de la fenêtre, avant la lacune.

**La preuve à exiger** (si la politique change). Un scénario écrit à la main par usage (homing, arrivée, arrêt) : une
lacune de `0x06` à l'intérieur de la fenêtre, puis des `0x06` à la même position pendant moins de 300 ms, et pas
d'immobilité. Les fenêtres restent séparées, et le silence seul ne vaut jamais arrêt.

**Traitement proposé : soumettre à l'humain** : la preuve d'immobilité doit-elle être continue ? Si oui, la remise à zéro
se fait à la lacune, y compris quand `still` n'est pas appelé pendant elle (Codex).

### C14 — des commandes et des résultats publics qui permettent des combinaisons sans sens

**Verdict : partielle.**

- `op` et `arg` portent la cible, le delta, la sentinelle `BSK_MARK_HERE` (`include/bsk_contract.h:76-82`) et l'`arg` de
  CUSTOM (`:68-73`) dans un seul `int32_t` (`:106-110`) : confirmé, et sans effet. Chaque op a un producteur unique dans
  HOTE ou le bouton (`cmd.c:301`).
- Les op réservées sans accusé : c'est **FZ3**. L'`arg` CUSTOM tronqué : **FZ4** et **FZ5**.
- `ok && err` de STORE : **jamais produit**. `get` pose `ok = e == ESP_OK` et `err = e != ESP_OK && e != NOT_FOUND`
  (`components/store/store.c:63-64`) ; PUT et DEL ne posent pas `err`, remis à zéro (`store.c:105`, `:109-110`). Le
  seul lecteur, `on_result` (`mark.c:136-137`), n'en serait pas trompé.
- Codex conclut lui-même qu'aucun `arg` hostile ne contourne HOTE : confirmé (FZ3 à FZ5).

**La preuve à exiger** et **le traitement proposé** : ceux de FZ3 à FZ5, dans la même décision. STORE : garder. Le
producteur est unique, et la combinaison impossible ne coûte rien ; à revoir seulement si la correction de C02 introduit
un état explicite de l'opération, comme Codex le suggère.

### C15 — le statut : une projection, pas une seconde autorité

**Verdict : confirmée, comme description.** Aucun défaut.

- `bsk_session_status` reconstruit l'instantané à chaque appel depuis ses autorités (`session.c:697-731`) : `moving` de
  MOUVEMENT, les bornes de LENS_RX, `mark_valid` de MARK. Aucun lecteur ne le réinjecte.
- `CAP_LIMITS_REPORTED` veut dire « un `0x06` lu », pas « des bornes admissibles » : `session.c:715`, dit en
  `:694-696` ; les bornes connues sont `limits_valid` (`:707`).
- `position_valid` ajoute READY (`session.c:705`) ; la LED mesure hors de READY sur `CAP_LIMITS_REPORTED`
  (`components/led/led.c:130`, `measured`) : deux prédicats différents, qui ne sont pas interchangeables.
- `CAP_APERTURE` et `CAP_APERTURE_READBACK` sont toujours posés ensemble (`session.c:714`) ; HOTE ne lit que le premier
  (`host.c:295`).

**Ce que coûte le statu quo** : rien dans le code ; un commentaire faux, ci-dessous. **Ce qu'il protège** : un seul
producteur, et des lecteurs qui ne recalculent rien. **La preuve à exiger** pour la documentation : la preuve mécanique
que seuls des commentaires changent.
**Traitement proposé : garder, documenter.** Dire dans `bsk_contract.h` ce que `CAP_LIMITS_REPORTED` veut dire (un
`0x06` lu, pas des bornes admissibles). Son commentaire d'aujourd'hui, « les butees sont annoncees, sinon mesurees au
homing » (`include/bsk_contract.h:46`), contredit `session.c:694-696` (« jamais mesurées »). Renommer `measured` de
`led.c` reste facultatif (Codex : « si nécessaire »). Le constat de C04 sur `oss` (`have64` collant) n'est pas de C15 :
il va avec FZ1 et C04.

### C29 — Moonlite : `:GP#` et `:GN#` rendent une position historique sans âge

**Verdict : confirmée** (une politique documentée).

- **Ce que fait le code.** `keep_position` garde la dernière position publiée avec `position_valid`, oubliée en OFF ou
  quand l'identité change (`host.c:100-115`) ; `moon_position` la rend quand la position n'est plus valide
  (`host.c:788-793`) ; `:GP#`, et `:GN#` sans `:SN` (`host.c:801-802`).
- **Ce qu'en disent les textes.** PROTOCOL.md § 4 : « `:GP#` rend la position quand elle est valide […] ; sinon, hors
  `READY` comme en `READY` sans elle, la dernière position valide lue, oubliée au retrait de l'objectif
  (`boot_state=off`) ou quand un autre objectif s'identifie, `0000#` sans elle ». La spec, § 4.5.4, [D26] (« Hors `READY`,
  `:GP#` répond comme la v1 ») et son [Audit] (en `READY` sans position valide, la dernière position gardée). Le code tient
  le contrat.
- **Le scénario.** En READY, le flux `0x06` arrêté 2 s, le `0x05` courant : `position_valid` devient faux
  (`session.c:705`), `f` rend `er link pos`, et `:GP#` rend la dernière position, sans fin, comme une mesure.
- **Pour la décision.** Le même dilemme a déjà été tranché pour `:GT#` : « `0000#` tant qu'elle est inconnue, parce que
  Moonlite n'a pas de forme pour “inconnue” (décision de l'humain) » (PROTOCOL.md § 4). Le driver INDI du dépôt parle
  Pinefeat (`f`), pas Moonlite (`6_Driver/indi/`, `pinefeat_cef`) ; les clients Moonlite sont des tiers (le driver
  `moonlite` de libindi).

**La preuve à exiger** (si le contrat change). Les attendus Moonlite de `sim/test/test_host135.c` (`t_moonlite`) changés à
la main, READY sans `0x06`, la reprise, OFF, la reconnexion, `:GN#` avec et sans `:SN` ; PROTOCOL.md § 4 dans le même
commit.

**Traitement proposé : soumettre à l'humain** (plan § 6.7) : garder la position historique (le contrat d'aujourd'hui,
[D26]), ou la retirer et définir la réponse « inconnue ». `0000#` est ambigu avec une vraie position 0, comme pour
`:GT#`.

## 4. Les commentaires et contrats inexacts : D1 à D9

Pour tous : **la preuve à exiger** est la preuve mécanique que seuls des commentaires changent (la méthode de #806), la
suite verte et le build du firmware ; aucun comportement ne bouge. **Traitement proposé : corriger le texte.**

### D1 — `components/store/store.c:4`

**Verdict : confirmée.** Le texte : « joué par aucun test hôte (les tests ont sim/store_sim.c, en mémoire) ». Or
`test_store` compile le vrai `store.c` contre un ESP-IDF simulé (`sim/test/programmes.sh`, entrée `test_store` ;
`sim/test/test_store.c:1-2`), joué par `run.sh` (`run.sh:24-25`, `:151-154`). Ce sont les tests de session qui ont
`sim/store_sim.c`.

### D2 — `components/store/CMakeLists.txt:4`

**Verdict : partielle.** Le texte : « la carte seule ; les tests hôte ont leur magasin en mémoire (sim/store_sim.c) ». Que
ce `CMakeLists.txt` ne serve qu'au build de la carte est vrai. La seconde moitié omet `test_store`, qui compile `store.c`
sur l'hôte (D1).

### D3 — `components/session/cmd.h:7`

**Verdict : confirmée.** Le texte : la boîte « délègue […] le rôle de la bague à ring.c ». `CMD_RING_SET` n'est servi par
aucun cas (`cmd.c:290`), n'est jamais déposé (`bsk_contract.h:66-67`) ; le rôle suit le commutateur, lu au `0x05`
(`ring.c:187`).

### D4 — `components/session/cmd.h:41-42`

**Verdict : confirmée, sans effet.** Le texte : « À n'appeler qu'en READY, où aucune autre requête n'est en vol ». L'appel
est dans l'étape `S_WATCH` (`session.c:521`), qui sert READY et RESTORING (`session.c:283`, `:323-324`). En RESTORING,
`cu.wait` est toujours faux : `CUSTOM` n'est admis qu'en READY (`cmd.c:177`), et RESTORING ne vient qu'au bout d'un
démarrage, qui part de POWERING, où la session d'avant est oubliée (`session.c:227-231`, `forget` -> `cmd_forget`,
`cmd.c:237-242`). `cmd_custom_poll` rend donc faux avant de toucher à TRANSACTION
(`cmd.c:216`).

### D5 — `components/host/host.c:50`

**Verdict : confirmée.** Le texte : `lt_op`, « CMD_LENS_CUSTOM, ou CMD_FOCUS_STOP ». `final` y pose aussi
`CMD_SET_MARK` et `CMD_CLEAR_MARK` (`host.c:218-220`, appelé pour `js` et `jx`, `host.c:423-424`).

### D6 — `components/host/host.c:855` et `:872`

**Verdict : confirmée.** `:855` : « `q`, son 0x1C retenu : aucune ligne n'en attendait avant elle » ; `js` et `jx`
passent par la même branche (`letter`, puis `h.lt_wait`). `:872` : « `q` : le 0x1C est parti » ; c'est aussi le `ok` d'une
écriture de marque rangée. `include/bsk_host.h:46-48` les nomme déjà tous les trois : il est juste, seuls ces deux
commentaires sont en retard.

### D7 — `components/sensor/CMakeLists.txt:6-8`

**Verdict : confirmée.** Le texte : « Une cible dont la table ne déclare pas le bus n'appelle rien de sht40.c, qui n'est
alors pas lié ». Il n'y a qu'une table, celle du C3, qui déclare le bus (`components/phy/pins.h:58-59`) ; toute autre
cible ne compile pas (`pins.h:60-61`, `#error`), et `sensor_board.c` nomme les broches sans condition
(`sensor_board.c:57`, `:63`, `:94`). La phrase décrit un cas qui ne peut pas exister.

### D8 — `components/host/host_usb.c:115`

**Verdict : confirmée.** Le texte : « 256 octets au plus ». Le tampon fait `USB_LINE_MAX` = 256 octets (`host_usb.c:50`),
mais une ligne en garde au plus 255 avant son NUL (`host_usb.c:154` : `len < USB_LINE_MAX - 1`) ; le 256ᵉ octet la fait
jeter. Le banc, lui, l'écrit juste (`sim/fuzz/hote.h:25`, `HOTE_LIGNE_MAX` 255 ; `sim/fuzz/README.md` : « 255 octets au plus »).

### D9 — `include/bsk_store.h:52`

**Verdict : confirmée.** Le texte : « Faux si la file est pleine : rien n'est déposé ». `bsk_store_request` refuse aussi
une clé de `BSK_STORE_KEY_MAX` caractères ou plus (`components/store/store.c:135` ; `sim/store_sim.c:108` de même).
Aucun appelant ne l'atteint aujourd'hui : la clé de la marque a 13 caractères (`mark.c:86-87`). **La garde est à
garder** : elle protège la copie de `store.c:136` dans une clé de 16 octets. Seul le texte change.

## 5. Ce que ce rapport n'a pas fait

- Aucune correction : le firmware, la suite, `run.sh`, la CI et `7_Docs/` sont inchangés. Les cas rangés de
  `sim/fuzz/cas/` aussi : `rejoue-tout` rend 37 cas, 0 écart, avant et après cette livraison.
- Les reproductions de C01 et C02 sont dans le banc (`sim/fuzz/repro_v1.c`, `repro_v1.sh`), pas dans la suite : elles
  échouent sur le code actuel par construction.
- Les nettoyages et les sources de vérité dédoublées (R, S, O, C06 à C13, C16 à C28) sont à V2.
