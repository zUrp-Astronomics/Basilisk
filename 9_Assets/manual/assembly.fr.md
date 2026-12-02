---
date: 2026-10-26
status: publication candidate
---

## Avant de commencer

Ce qu'il faut :

- commander un PCB assemblé à partir des fichiers Gerber, BoM et placement ; ou, si on l'assemble soi-même, souder à la main un QFN et des composants 0402 ;
- imprimer du PC-CF : 285 °C à la buse, 115 °C au plateau ;
- flasher une carte par USB ;
- pour le pilote INDI étendu seulement : Linux, CMake et libindi 2.

Ce qui peut arrêter, chacun expliqué là où il mord :

- des pièces à stock faible ou nul : Commander la carte, ci-dessous ;
- le contact des pogos, et un assemblage que personne n'a vérifié à partir de ces fichiers : État de l'assemblage, ci-dessous ;
- un connecteur USB-C qui ne marche que dans un sens : l'onglet Installation.

## Les pièces sur l'établi

| Pièce | Source |
|---|---|
| Carte Basilisk v1.0 et composants | [Dossier de fabrication](../../1_Board/README.fr.md) |
| Boîtier, parties haute et basse | [3MF du boîtier](../../3_3D-Models/Basilisk_v1.0_enclosure.3mf) |
| Entourage USB | [3MF USB](../../3_3D-Models/Basilisk_v1.0_USB.3mf) |
| Fût métallique mâle, vis et loquet | Un demi-kit de bagues Meike MK-S-AF3A 10/16 mm |
| Fixation de la caméra | Trois vis M2.5×12 |
| Caméra | Un modèle indiqué dans [La bête](overview.en.md) |

La [nomenclature mécanique](../../2_Hardware/Basilisk_v1.0_BoM.csv) est distincte de celle de la carte. L'[assemblage STEP](../../2_Hardware/Basilisk_v1.0_enclosure.step) contient les pièces du boîtier à adapter.

## Commander la carte

Utiliser les Gerber, BoM et fichiers de placement du dossier de fabrication. Les paramètres sont **2 couches, épaisseur 1,0 mm, cuivre 1 oz, masque noir, sérigraphie blanche, HASL RoHS**. L'assemblage se fait sur la face supérieure uniquement. P1–P10 sont dix pogo pins individuels ; CN2 n'est pas monté comme connecteur séparé.

L'assemblage JLCPCB est la voie documentée. À la main, il faut souder un microcontrôleur QFN, des passifs 0402 et de petits composants de puissance à pad exposé.

**Vérifier le stock d'abord.** `P70-6000045R` (le pogo pin, dix par carte) était à 0 chez LCSC le 2026-11-05. `SHT40-AD1F-R2`, `GT-USB-7101A` et `T527I476M010ATE200` sont à stock faible dans la colonne de stock JLCPCB de la BoM, un fichier d'octobre 2026 (299, 613 et 822 unités). Vérifier les quatre avant de commander. Aucune pièce de remplacement n'est établie.

## Imprimer et ajuster

Pour les parties structurelles haute et basse, **le PC-CF est le matériau utilisé et validé sur les pièces du projet**. Le PETG est une alternative envisagée ; ABS et ASA n'ont pas été essayés. Ne pas utiliser de PLA pour ces pièces structurelles. L'entourage USB est en PETG transparent pour laisser voir la LED.

Les 3MF portent leurs réglages de tranchage (PrusaSlicer 2.9.6, profil Prusa CORE One, buse HF 0,4 mm). Les voici, pour savoir avant d'imprimer si la machine les atteint. Sur une autre imprimante, ils disent ce que demande le profil de l'auteur, pas ce qu'il faut à cette imprimante-là.

| Réglage | Boîtier | Entourage USB |
|---|---|---|
| Profil de filament | Prusament PC Blend Carbon Fiber | Prusament PETG |
| Buse | 285 °C | 255 °C |
| Plateau | 115 °C, première couche 110 °C | 85 °C |
| Hauteur de couche | 0,2 mm | 0,1 mm |
| Périmètres | 2 | 2 |
| Remplissage | 15 %, grille | 15 %, grille |
| Supports | Automatiques, depuis le plateau seulement | Automatiques désactivés, aucun forçage dans le fichier |

Vérifier l'ajustement du loquet avec votre matériau et votre imprimante : une reprise de quelques dixièmes de millimètre peut être nécessaire. Les trois vis M2.5×12 remplacent les M2.5×8 de la plaque avant de la caméra ; elles compensent la hauteur ajoutée et maintiennent des filets en prise.

## État de l'assemblage

L'assemblage final v1.0 avec les 3MF fournis n'a pas encore été vérifié et aucune séquence de montage pas à pas n'est validée. Un point est déjà connu : sur la carte de l'auteur, les pogos n'ont pris contact qu'après un réglage de tolérance ([rapport de confiance § 1](../../7_Docs/TRUST.fr.md#1-ce-que-promet-le-firmware)). On ne sait pas encore si les 3MF publiés le contiennent. Les fichiers et indications de matériaux sont disponibles ; il manque encore ce dernier contrôle d'ajustement et ses photographies pour constituer un guide de reproduction complet. Aucun couple, épaisseur de cale ou ordre de serrage n'est inventé pour combler ce manque.

![Boîtier Basilisk, rendu CAO de la précédente révision v1.0b](../basilisk-enclosure.webp)

L'illustration montre la **v1.0b**, révision précédente ; utiliser les fichiers v1.0 liés ci-dessus.

Ne pas fermer le boîtier tout de suite : l'[Installation](setup.en.md) met le firmware en place, puis donne le contrôle à faire d'abord.
