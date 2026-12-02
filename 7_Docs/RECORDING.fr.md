# Le fichier d'enregistrement d'un objectif

[English](RECORDING.md)

**Date** : 2026-10-29
**Dernière révision** : 2026-10-29
**Statut** : actif — le format du fichier que télécharge l'assistant « Enregistrer un objectif » de la page de banc ; le fichier nomme ce document
**Référencé par** : `5_App/emount-bench.html` (`capPacket`, la ligne `# format:` du fichier), `5_App/test/test_app_vm.cjs`, `7_Docs/README.md`, `7_Docs/README.fr.md`

Ce document suffit pour lire un paquet sans le code de la page. Le contenu des lignes enregistrées, lui, est celui de
`PROTOCOL.md` § 3.2 (`CAPTURE`), auquel il renvoie.

## 1. Ce que c'est

L'assistant « Enregistrer un objectif » (« Record a lens ») de `5_App/emount-bench.html` fait la trace d'un objectif en
**étapes** : chacune est un enregistrement de la carte (`CAPTURE START`, puis `CAPTURE STOP`), déchargé aussitôt
(`CAPTURE DUMP`). La carte n'en tient qu'un à la fois, 112 Ko, une vingtaine de secondes : d'où les étapes, chacune
nommée par l'utilisateur. Le paquet est **un seul fichier texte**, `emount-bench-recording-<date>.txt`, que
l'utilisateur joint à l'issue « nouvel objectif » du dépôt (`.github/ISSUE_TEMPLATE/new-lens.yml`).

Rien n'y est filtré, masqué ni retouché : les lignes de chaque étape sont celles que la carte a déchargées, dans leur
ordre (décision de l'auteur du 2026-10-29 : la trace est celle de l'utilisateur). La page ne les analyse pas et ne
contrôle pas l'identité de l'objectif.

Le fichier est en UTF-8 (les lignes de la carte sont en ASCII ; un nom d'étape peut ne pas l'être), chaque ligne finie
par `\n`.

## 2. La forme

```
# emount-bench lens recording
# format: 7_Docs/RECORDING.md (https://github.com/zUrp-Astronomics/basilisk)
# date: 2026-10-29T21:31:00.123Z
# v: 1.3
# i: SAMYANG AF 135mm F1.8
# DEBUG: ok reset=poweron dropped=41 … heap_free=60100 heap_min=56900
# DEBUG at connection: ok reset=poweron dropped=3 … heap_free=61200 heap_min=57344
# steps: 2

=== step 1: démarrage, objectif monté pendant l'enregistrement
# CAPTURE STOP: ok lines=812 bytes=40310
# CAPTURE DUMP: ok capture lines=812 bytes=40310 full=0
# received: lines=812 bytes=40310
* xdetect …
* tx … F0 …
…
# end: capture end lines=812

=== step 2: bague tournée dans un sens puis dans l'autre
…
```

Trois sortes de lignes, reconnues à leur début :

- **`# `** : une ligne de la page, `# <clé>: <valeur>`. La valeur est la réponse de la carte telle quelle, ou
  `(no reply)` quand la carte n'a pas répondu.
- **`=== step`** : `=== step <k>: <nom>` ouvre l'étape `<k>` (de 1 au nombre de `# steps:`) ; `<nom>` est le texte que
  l'utilisateur a donné à l'étape, libre, jusqu'à la fin de la ligne.
- **`* `** : une ligne enregistrée par la carte. Elle appartient à l'étape ouverte au-dessus d'elle.

Une ligne vide ne porte rien : elle sépare l'en-tête et les étapes, pour l'œil.

Aucune ligne enregistrée ne commence par `# ` ni par `===` (`PROTOCOL.md` § 3.2 : chacune commence par `* `) : le
découpage ne dépend que du premier caractère de chaque ligne.

## 3. L'en-tête

| Ligne | Ce qu'elle dit |
|---|---|
| `# emount-bench lens recording` | la première ligne du fichier, toujours la même |
| `# format:` | ce document, son chemin dans le dépôt |
| `# date:` | l'instant du téléchargement, ISO 8601 en UTC, lu sur l'horloge de l'ordinateur |
| `# v:` | la réponse de la carte à `v`, lue à la connexion : la version de son firmware (`PROTOCOL.md` § 2) |
| `# i:` | la réponse de la carte à `i`, lue au téléchargement, après la dernière étape : l'identité de l'objectif monté à ce moment (`PROTOCOL.md` § 2), ou le refus de la carte (`er nolens`, `er busy boot`…) |
| `# DEBUG:` | la réponse de la carte à `DEBUG`, lue au téléchargement : son diagnostic à la fin du paquet (`PROTOCOL.md` § 3, ligne `DEBUG` : `dropped`, `pair_late`, `heap_free`, `heap_min`…) |
| `# DEBUG at connection:` | la réponse de la carte à `DEBUG`, lue à la connexion |
| `# steps:` | le nombre d'étapes qui suivent |

`v` et `DEBUG at connection` sont ceux de la dernière connexion avant le téléchargement. Si l'objectif a changé entre
deux étapes, ou la carte entre deux connexions, le fichier ne le dit pas : seule la trace elle-même le montre (le
`0x07` de l'identification, `* xdetect`, l'instant `<t>` qui recule après un redémarrage de la carte).

## 4. Une étape

Après sa ligne `=== step`, dans cet ordre :

| Ligne | Ce qu'elle dit |
|---|---|
| `# CAPTURE STOP:` | la réponse de la carte au premier `CAPTURE STOP` de l'étape qui en a eu une : `ok lines=<n> bytes=<b>` arrêtée par l'utilisateur ; `er range full` arrêtée seule avant, le tampon plein ; `er range stopped` déjà arrêtée par un `CAPTURE STOP` précédent dont la réponse n'est pas arrivée (`PROTOCOL.md` § 3.2) |
| `# CAPTURE DUMP:` | la tête du déchargé, telle que reçue : `ok capture lines=<n> bytes=<b> full=0\|1` |
| `# received:` | ce que la page a reçu entre la tête et la fin : `lines=<n>` les lignes, `bytes=<b>` leurs octets, chacune et sa fin de ligne comptées |
| `* …` | les lignes reçues, telles quelles, dans l'ordre du déchargé |
| `# end:` | la fin du déchargé, telle que reçue : `capture end lines=<n>` |

**Une étape entière** : `received` dit les mêmes `lines` et `bytes` que la tête, et `end` le même `lines`. Sinon le
déchargé n'est pas arrivé entier : la page l'a dit à l'utilisateur, garde l'étape et la marque « incomplète » ; ses
lignes sont celles reçues, rien n'est reconstruit, et une ligne manquante peut faire d'une différence (`~<tt>`) qui la
suit une trame fausse.

**Une étape pleine** : `full=1` dans la tête. Le tampon de la carte s'est rempli et l'enregistrement s'est arrêté à la
première ligne qui n'y tenait plus (`PROTOCOL.md` § 3.2, « Le tampon plein ») : la fin du geste de l'étape peut manquer.
La page l'a dit à l'utilisateur ; `# CAPTURE STOP:` vaut alors `er range full` (l'enregistrement s'était arrêté seul
avant lui, `PROTOCOL.md` § 3.2).

Une étape refaite remplace l'ancienne à sa place : le fichier n'a que la dernière.

## 5. Lire les lignes d'une étape

Les règles de `PROTOCOL.md` § 3.2, « Lire un paquet », appliquées à **chaque étape séparément** : une ligne à la
fois, de haut en bas ; une ligne entière (une trame, ou ses morceaux `+<off>/<len>#<id>` réassemblés) est la référence
de son sens et de son type ; une ligne `~<tt>` se reconstruit contre elle ; les autres lignes ont leur forme de
`PROTOCOL.md` § 3. Chaque étape est un enregistrement à part, commencé par son propre `CAPTURE START` : ses références
sont les siennes (la première trame de chaque sens et de chaque type y est entière) et la numérotation `#<id>` des
morceaux y repart de 1. Un lecteur oublie donc ses références et ses morceaux à chaque `=== step`.

`<t>` est l'instant en millisecondes depuis le démarrage de la carte : il continue d'une étape à l'autre, sauf si la
carte a redémarré entre elles.

## 6. Ce que le fichier ne porte pas

- Les commandes que la page envoie pendant une étape (son sondage, les gestes de l'utilisateur) : l'enregistrement
  contient ce que `LOG ALL` écrirait, pas la ligne USB (`PROTOCOL.md` § 3.2).
- Le journal de la page (bouton Exporter), qui est un autre fichier.
- La version de la page : la page ne la connaît pas ; l'utilisateur la donne dans le champ `page` de l'issue.
