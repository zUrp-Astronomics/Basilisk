# Interopérabilité Sony E-mount

[English](README.md)

Une référence côté boîtier pour les projets qui doivent alimenter, identifier et piloter un objectif en monture E. Elle réunit des captures originales, des travaux publics antérieurs et de l'analyse statique explicitement signalée. C'est une référence d'interface, pas l'implémentation d'un objectif propriétaire ni une promesse de compatibilité universelle.

## Lire dans cet ordre

1. [Preuves et périmètre](provenance.fr.md) : ce qui est observé, déduit ou simulé, et ce que cette édition omet.
2. [Protocole commun](protocol.fr.md) : contacts, poignée de main, trames, disposition des messages, encodages et désaccords.
3. [Samyang](samyang.fr.md) : comportement de l'AF 135, différences entre modèles et interface Custom restreinte.
4. [Tamron](tamron.fr.md) : règles d'admission, changements de phase, mouvement et limites des preuves statiques.
5. [Guide des captures](traces.fr.md) : journaux originaux et leur contexte historique. [Manifeste des captures](traces/manifest.json).

Les offsets commencent après l'octet de type d'un message ; les tailles incluent cet octet. Tout fait réutilisé ailleurs garde sa source et son périmètre de modèle et de version. Les identifiants numériques de section des références par marque restent disponibles pour les commentaires du firmware.

## Comment la lire

Le [manuel](../MANUAL.fr.md) couvre la réalisation et l'usage. Commencer ici par la provenance : les captures réelles, le code du contrôleur et les analyses de firmwares n'ont pas la même portée. Le simulateur n'ajoute pas une preuve matérielle.

Le protocole commun donne contacts, trames, tailles et champs ; les deux suppléments expliquent les différences utiles au contrôleur. Les conclusions d'interopérabilité sont conservées, les détails internes de calibration et de programmation usine sont écartés. Les onze captures publiées restent intactes pour préserver leur valeur de preuve.

## Licence

Voir la [licence et les mentions tierces](../../README.md#licence) du dépôt. L'attribution des travaux antérieurs reste dans [Travaux antérieurs](protocol.fr.md#10-travaux-antérieurs).
