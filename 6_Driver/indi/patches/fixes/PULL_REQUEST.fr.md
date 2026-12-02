# Pinefeat CEF : correctifs de la lecture des réponses, de la cadence de rafraîchissement et des états Busy

[English](PULL_REQUEST.md)

**Date** : 2026-10-19
**Dernière révision** : 2026-10-23
**Statut** : prêt — description de la pull request de `patches/fixes/` pour indilib/indi, non soumise (l'auteur
contactera Pinefeat d'abord) ; le titre ci-dessus est celui de la PR, son corps est tout ce qui suit le trait
**Référencé par** : `6_Driver/indi/README.md`, `6_Driver/indi/UPSTREAM.md`

---

Cette série corrige huit défauts du driver de focuser Pinefeat CEF (`drivers/focuser/pinefeat_cef.{h,cpp}`), un
commit par défaut, et passe la version du driver à 1.2. Elle s'applique sur `master` tel qu'il est au commit 1dd9b34f24 (v2.2.5). Rien
d'autre ne change : le protocole, les propriétés, leurs noms et les commandes envoyées sont les mêmes, sauf là où un correctif dit
le contraire.

## Les correctifs

1. **Lire chaque réponse comme une chaîne, sans sa fin de ligne.** `tty_nread_section()` garde le délimiteur et n'écrit pas de
   zéro terminal quand la réponse remplit le tampon, et `sendCommand()` transmettait ces octets bruts :
   - une réponse de 15 caractères et son `\n` remplissent `CEF_BUF` (16 octets) sans zéro terminal, et `strstr()`,
     `sscanf()`, `setText()` et le log lisent au-delà du tampon ;
   - la fin de ligne est gardée dans les textes affichés : `FIRMWARE_VERSION` affiche `1.3\n`, de même que `FOCUS_DISTANCE`,
     `RANGE_APERTURE` et le log (`Detected firmware version 1.3\n.`) ;
   - `ERR_NC()` testait `strcmp(res, "nc") > 0` : vrai pour `nc\n` seulement à cause de sa fin de ligne, et vrai aussi pour toute réponse
     classée après `nc`, loguée comme « lens is not attached » au lieu de son propre texte.

   `sendCommand()` remplace désormais la fin de ligne (`\n`, et un `\r` qui la précède) par le zéro terminal, dans `CEF_BUF`,
   et `ERR_NC()` compare la réponse entière à `nc`.
2. **Formater les déplacements de mise au point en non signé.** `moveFocusAbs()` et `moveFocusRel()` écrivaient un `uint32_t` avec `%d`. Aucun
   effet visible dans la plage des propriétés ; au-delà de `INT32_MAX`, la commande deviendrait négative. Désormais `%u`.
3. **Afficher l'ouverture avec une décimale.** `ABS_APERTURE` et `REL_APERTURE` étaient formatées `%.f` : f/5.6 s'affichait 6,
   f/1.8 s'affichait 2. La valeur envoyée était juste ; seul l'affichage l'arrondissait. Désormais `%.1f`.
4. **Rafraîchir l'état une fois par seconde.** `TimerHit()` rafraîchit dès qu'une seconde s'est écoulée depuis `lastUpdate`, mais
   `lastUpdate` n'était fixé que par le constructeur et par `CALIBRATE` : une seconde plus tard, le test était vrai à chaque passage du minuteur,
   toutes les 50 ms, ce qui envoyait `e` vingt fois par seconde et, à l'arrêt, `e f r d a`, cent commandes par seconde.
   `lastUpdate` est désormais fixé à chaque rafraîchissement. `CALIBRATE` garde son délai.
5. **Terminer un déplacement ou une calibration Busy quand l'état ne peut pas être lu.** Un déplacement met la position en Busy, un
   `CALIBRATE` accepté met en Busy la position et `FOCUS_MAX`. Seul un rafraîchissement où `f`, `r`, `d` et `a` répondent tous y mettait fin : un objectif
   retiré (`f` qui répond `nc`) les laissait Busy pour toujours. Une fois que `e` rapporte le focuser à l'arrêt, une lecture qui échoue fait désormais passer
   en Alert chacune de celles qui sont encore Busy.
6. **Loguer une seule fois une position illisible, pas à chaque rafraîchissement.** Sans objectif, « Can't read focus position: lens
   is not attached. » était logué à chaque rafraîchissement, aussi longtemps que l'objectif restait absent. Il est désormais logué à sa
   première apparition, et de nouveau seulement si la réponse change ou après qu'une position a été lue ; chaque connexion le logue à nouveau.
7. **Donner à chaque réponse `CEF_TIMEOUT` en tout.** `tty_nread_section()` attend jusqu'à `CEF_TIMEOUT` pour chaque octet et s'arrête
   à `CEF_BUF` octets : sa borne est en octets, pas en temps. Un contrôleur, ou n'importe quoi d'autre sur le port, qui envoie un
   octet toutes les deux secondes sans délimiteur retenait le driver pendant des dizaines de secondes, et le client avec lui. La réponse est
   désormais lue octet par octet contre une seule échéance, `CEF_TIMEOUT` après la commande : chaque octet n'est attendu que le temps qu'il
   en reste. Une réponse qui arrive à temps est lue comme avant, avec les mêmes erreurs (un délai dépassé, un débordement à
   `CEF_BUF` octets).
8. **Ne pas prendre le reste d'une ligne périmée pour la réponse suivante.** `tcflush()`, avant chaque commande et après chaque réponse,
   ne jette que ce qui est déjà reçu : quand il coupait en deux une réponse en retard, le reste arrivait après lui et était lu comme
   la réponse de la commande suivante. L'entrée en attente est désormais lue puis jetée, ce qui montre où elle se termine ; si elle
   se termine au milieu d'une ligne, le reste de cette ligne est jeté avant la réponse, dans l'échéance de la réponse (correctif 7) ; seule
   l'entrée déjà reçue au début de la commande est lue, pour qu'un contrôleur qui continue d'émettre ne puisse pas retenir le
   driver. L'entrée n'est plus vidée après la réponse. Une réponse en retard qui arrive entière après l'envoi de la commande suivante
   est encore prise pour la réponse de celle-ci : le protocole ne porte rien qui lie une réponse à sa commande. Le coût : si le
   reste d'un fragment périmé n'arrive jamais, la réponse de la commande suivante est prise pour lui et jetée, et cette commande
   échoue après `CEF_TIMEOUT`, comme sans réponse ; la ligne est de nouveau propre pour la commande d'après.
9. **Passer la version du driver à 1.2.**

## Comment c'est vérifié

- Compilé contre libindi 2.2.5 (le PPA d'INDI, Ubuntu 26.04), avec `-Wall -Wextra` : aucun avertissement.
- Les lignes que touche chaque commit passent `astyle` avec les options du README d'INDI, comme le fait `scripts/check-codestyle.sh`.
- Le binaire du driver lancé seul, piloté en XML INDI sur son entrée et sa sortie standard, contre un faux contrôleur
  Pinefeat scripté sur un pty (`v f r e a d s c`, `er` à tout le reste). Pour chaque correctif, un contrôle montre le défaut sur
  le driver non patché, où il échoue avec le symptôme qu'il déclare, et passe avec la série (le correctif 2 n'a pas d'effet visible
  dans la plage des propriétés, et la lecture au-delà du tampon du correctif 1 n'a pas de symptôme déterministe : le driver non patché
  est donc contrôlé sur la fin de ligne et sur `ERR_NC()`). Les mêmes contrôles du comportement existant du driver passent sur les deux :
  connexion avec les firmwares 1.3, 1.2, 0.9 et 2.0 (`r` lu seulement à partir du mineur 3, comme avant), déplacements absolus et relatifs,
  vitesse, ouverture, `CALIBRATE` ; et un contrôleur qui émet sans délimiteur, sans fin et vite : chaque commande échoue
  dans `CEF_TIMEOUT` (plus une marge pour que l'erreur parvienne au test), et le driver reprend une fois qu'il s'arrête. Ce contrôle
  passe aussi sur le driver non patché, qui déborde aussitôt de `CEF_BUF` : il garde le correctif 8, dont le reste d'une ligne périmée est
  lu dans la même échéance. Le contrôle du correctif 7 est le cas lent, un octet toutes les 1,5 s : le driver non patché y échoue.
- **Non vérifié sur un adaptateur Pinefeat** : nous n'en avons pas. Le faux contrôleur suit les réponses que le driver lui-même
  lit ; ses temps sont inventés.

## Ce que cela ne change pas

- Les bornes de `r` : la borne basse n'est toujours pas utilisée, et `FOCUS_MAX` ne prend toujours la borne haute qu'après
  `CALIBRATE`. Savoir si `r` est fiable avant une calibration, c'est au contrôleur de le dire, pas à nous.
- `r` n'est toujours lu que quand le mineur de la version du firmware vaut 3 ou plus.
- Aucune propriété, aucun nom, aucun libellé ni aucune commande n'est ajouté, retiré ou renommé.
