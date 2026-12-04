La mécanique hors carte.

[English](README.md)

## Fichiers

| Fichier | Contenu |
|---|---|
| `Basilisk-v1.0_enclosure.step` | le boîtier v1.0 : toutes ses pièces, dans un seul fichier STEP |
| `Basilisk-v1.0_bom.csv` | la nomenclature du matériel hors carte (ci-dessous) |
| `Basilisk-v1.0b_enclosure.png` | une capture du boîtier v1.0b ; aucun rendu du boîtier v1.0 n'est fourni |

La carte a sa propre nomenclature, dans `1_Board/`. Les fichiers prêts à imprimer sont dans `3_3D-Models/`.

## Nomenclature (hors carte)

- **1 demi-kit Meike MK-S-AF3A.** Le kit est une paire de bagues macro de 10 et 16 mm : on n'y prend que le fût
  métallique mâle, ses vis et son loquet.
- **3 vis M2.5×12.**

## Les vis de la caméra

Les 3 vis M2.5×12 remplacent les 3 vis M2.5×8 d'origine de la plaque avant de la caméra : elles compensent la hauteur
ajoutée et gardent des filets en prise.

## Caméras

**Conçu pour** : les caméras planétaires Player One non refroidies, au format hexagonal. La liste relevée sur le site
de Player One le 2026-10-20 :

- Mars-C, Mars-C II, Mars-M II, Mars 662M ;
- Neptune-C, Neptune-M, Neptune-C II, Neptune 664C ;
- Uranus-C, Uranus-M ;
- Saturn-C SQR, Saturn-M SQR (SQR désigne le capteur carré IMX533 ; le boîtier est le même).

Les caméras solaires Player One ont le même format, mais l'auteur doute de leur usage.

**Hors de cette conception, pour l'instant** : les caméras refroidies. Il faut une vraie caméra en main pour en vérifier la
mécanique.

**Non vérifiées** : ZWO et ToupTek. Peut-être, mais rien n'est vérifié.
