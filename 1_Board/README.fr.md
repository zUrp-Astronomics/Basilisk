Les fichiers de fabrication de la carte, tels que les sort l'outil de CAO.

[English](README.md)

## Fichiers

| Fichier | À quoi il sert |
|---|---|
| [`Basilisk-v1.0_0-README.fr.txt`](Basilisk-v1.0_0-README.fr.txt) | les paramètres de fabrication en texte brut ([anglais](Basilisk-v1.0_0-README.txt) : `Basilisk-v1.0_0-README.txt`) |
| [`Basilisk-v1.0_1-Schematics.pdf`](Basilisk-v1.0_1-Schematics.pdf) | le schéma |
| [`Basilisk-v1.0_1-Schematics.png`](Basilisk-v1.0_1-Schematics.png) | le schéma, en image |
| [`Basilisk-v1.0_2-view_top.png`](Basilisk-v1.0_2-view_top.png) | vue de dessus de la carte |
| [`Basilisk-v1.0_2-view_bot.png`](Basilisk-v1.0_2-view_bot.png) | vue de dessous de la carte |
| [`Basilisk-v1.0_2-view_3D.png`](Basilisk-v1.0_2-view_3D.png) | vue 3D de la carte assemblée |
| [`Basilisk-v1.0_2-view_3D.step.zip`](Basilisk-v1.0_2-view_3D.step.zip) | le modèle 3D de la carte assemblée, un fichier STEP dans un zip |
| [`Basilisk-v1.0_3-Gerber.zip`](Basilisk-v1.0_3-Gerber.zip) | les Gerber et perçages, pour le fabricant de la carte. Son `How-to-order-PCB.txt` n'est qu'un lien vers le guide de commande d'EasyEDA |
| [`Basilisk-v1.0_4-BoM.xlsx`](Basilisk-v1.0_4-BoM.xlsx) | la nomenclature, avec les références LCSC. Ses colonnes de stock et de prix sont un instantané, pas les valeurs du jour |
| [`Basilisk-v1.0_5-PnP.xlsx`](Basilisk-v1.0_5-PnP.xlsx) | le fichier de placement, coordonnées en mm |

## Avant de commander

Les vues sont bleues. La fabrication demande un **masque noir** : commander du noir, et s'attendre à une carte qui ne ressemble
pas aux images.

Le fichier de placement liste CN2, le connecteur de monture du schéma, et la BoM non : CN2 n'est pas monté. P1–P10, dix pogo
pins individuels, en tiennent lieu, et eux sont montés.

Les paramètres et les pièces à vérifier avant de commander sont dans le [manuel](../7_Docs/MANUAL.fr.md#commander-la-carte).
