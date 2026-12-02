---
date: 2026-10-26
status: publication candidate
---

## Firmware et première connexion

**La carte v1.0 n'a qu'un bon sens.** Son connecteur USB-C ne marche que dans une orientation : retourné, le câble alimente la carte sans atteindre le PC. Pas de port série ? Retourner le câble avant d'accuser autre chose. Une carte vierge n'a pas de firmware pour le signaler par sa LED.

Le bloc **Install** ci-dessous programme la carte par USB. Il demande un navigateur avec Web Serial : Firefox 151 ou plus, Chrome ou Edge, sur ordinateur. Firefox figure ici parce qu'il a Web Serial ; il n'a été essayé ni avec le programmateur ni avec le banc. Une carte vierge prend l'autre voie : Première programmation d'une carte vierge, ci-dessous. Le bloc écrit l'image complète de la release : **cette installation efface la marque de mise au point enregistrée dans la carte**. Pour une mise à jour qui la conserve, utiliser le paquet `_flash.zip` de la release et son script `flash.sh` ou `flash.cmd` ; le [manuel du dépôt](../../7_Docs/MANUAL.fr.md) décrit cette voie hors ligne.

Ouvrir le **banc** de cette page, sélectionner le port USB de la carte et se connecter. Banc et firmware proviennent de la même release. Monter un objectif et attendre l'état prêt. Son identité, ses bornes de focus et sa plage d'ouverture doivent apparaître avant de commander un mouvement. Une seule application peut utiliser le port série : déconnecter le banc avant d'ouvrir le logiciel astro.

Pour une nuit sans réseau, télécharger auparavant le fichier `_bench.html` de la release : c'est le banc autonome. Si l'accès depuis un fichier local est refusé, servir son dossier avec `python3 -m http.server` et l'ouvrir depuis `http://localhost:8000/`. Le navigateur doit fournir Web Serial, comme ci-dessus.

### Première programmation d’une carte vierge

**Prendre esptool.** Les cinq prototypes ont été programmés ainsi, parfois au deuxième essai. Le programmateur web a lui aussi flashé une carte depuis cette page, mais rien n'indique que cette carte était vierge.

Télécharger le `_flash.zip` de la dernière [release](https://github.com/zUrp-Astronomics/basilisk/releases), l'extraire et, depuis son dossier, avec le port réel de la carte :

```sh
pip install esptool
bash flash.sh /dev/ttyACM0   # Linux
flash.cmd COM3               # Windows
```

Relancer si la première tentative ne parvient pas à se connecter. Le [manuel du dépôt](../../7_Docs/MANUAL.fr.md) dit ce qu'écrivent ces scripts.

Avant le premier flashage, la carte peut apparaître puis disparaître en boucle dans Windows : l’ESP32-C3 tente de démarrer sur une flash vide, redémarre automatiquement et réinitialise son interface USB. Ce comportement est [documenté par Espressif dans sa FAQ](https://documentation.espressif.com/api/resource/path/docs%2Fprojects%2Fesp-faq%2Fen%2Flatest%2Fesp-faq-en-master.pdf). Après un flashage complet réussi, la connexion USB est devenue stable.

## Contrôler avant de fermer le boîtier

Firmware en place, boîtier encore ouvert. Rien de plus à installer : la LED et le banc en disent assez.

1. **La carte seule.** Brancher l'USB-C, dans le bon sens. Fixe pendant 1 s, puis une douce ondulation toutes les 10 s : sous tension, pas d'objectif. Le banc se connecte.
2. **Avec un objectif.** En monter un. Un long éclair, un clignotement lent et faible, puis une montée rapide et une respiration lente : prêt. Le banc affiche son identité, ses bornes de focus et sa plage d'ouverture.
3. **Ça bouge.** Demander un petit mouvement de focus et un changement d'ouverture. Le banc affiche les nouvelles valeurs.

Toujours l'ondulation avec un objectif monté, ou un double éclair toutes les 2 s : la carte ne voit pas l'objectif, ou n'arrive pas à le démarrer. Le contact des pogos est le suspect connu de ce montage ; un suspect, pas un diagnostic. Lire la LED, dans l'onglet Utilisation, donne les autres motifs.

Recommencer une fois fermé : c'est la fermeture qui peut éloigner les pins de l'objectif. Si un objectif ne tient pas boîtier ouvert, les étapes 2 et 3 attendent jusque-là. Réussir dit que la carte parle à cet objectif, et rien de plus sur la mécanique.

## Ekos / INDI

Sélectionner **Pinefeat CEF** comme focuser et choisir le port série de la carte. Le pilote INDI standard gère le focus et le diaphragme. Celui du dépôt ajoute la marque, la relecture de l'ouverture, l'identité et le redémarrage de l'objectif, la luminosité de la LED, les bornes de focus rapportées et les propriétés du capteur.

Le pilote fourni nécessite **libindi 2**. Depuis la racine du dépôt :

```sh
cmake -S 6_Driver/indi -B build/indi
cmake --build build/indi
sudo cmake --install build/indi
```

Installer auparavant les outils de compilation C/C++, CMake, pkg-config et le paquet de développement libindi. Sous Ubuntu, ce paquet vient du [PPA d'INDI](https://launchpad.net/~mutlaqja/+archive/ubuntu/ppa) (`sudo add-apt-repository ppa:mutlaqja/ppa`) : il sert à fournir libindi 2, car `cmake` refuse de compiler ce pilote contre libindi 1.9.9. En octobre 2026, il ne publiait libindi 2 que pour Ubuntu 26.04. L'installation va par défaut dans `/usr/local` ; conserver ce préfixe pour laisser intact le pilote de la distribution. `command -v indi_pinefeat_cef_focus` indique le binaire trouvé. Le périphérique INDI conserve le nom amont **Pinefeat EF Lens Controller**. Le réglage du débit série n'a pas d'effet sur l'USB natif.

La [référence du pilote](../../6_Driver/indi/README.fr.md) détaille ses propriétés, sa provenance et ses séries de correctifs.

## ASCOM et autres clients

Utiliser le [pilote ASCOM Pinefeat](https://github.com/pinefeat/cef135) et choisir le port COM de la carte. Basilisk implémente son contrat de commandes USB. État : les commandes qu'envoie ce pilote sont jouées contre le simulateur ([contrat USB § 2.1](../../7_Docs/PROTOCOL.fr.md#21-le-driver-ascom-de-pinefeat)). Aucun essai sur carte n'est publié.

Les clients Moonlite peuvent piloter le focus et lire la température. Ce protocole rend **0 °C quand la température est inconnue** ; le banc et l'extension INDI Basilisk peuvent représenter explicitement cette absence. Pour un autre client, suivre le [contrat USB](../../7_Docs/PROTOCOL.fr.md).

## Commutateur Custom du Samyang AF 135

Pour ce modèle reconnu, la [tool station](../../5_App/tool_station/) permet de lire et régler les affectations M1/M2 : AF, MF ou commande du diaphragme par la bague (AP). Ce réglage réside **dans la flash de l'objectif**, contrairement à la marque de Basilisk.

Le [manuel du dépôt](../../7_Docs/MANUAL.fr.md) donne les commandes et le périmètre. L'outil demande confirmation avant d'écrire et relit le réglage. **Couper puis remettre l'alimentation de l'objectif après une lecture comme après une écriture.** Cette configuration est facultative ; le pilotage normal du focus et du diaphragme n'en a pas besoin.
