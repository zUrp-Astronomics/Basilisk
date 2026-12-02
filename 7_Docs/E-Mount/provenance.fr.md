# Preuves et limites de publication

[English](provenance.md)

## Les preuves ont une portée

| Source | Ce qu'elle établit | Ce qu'elle n'établit pas |
|---|---|---|
| Capture originale du projet | Les octets et les événements observés avec l'objectif et la session de carte nommés | Toutes les révisions, tous les objectifs, une arrivée physique déduite d'une position commandée |
| Firmware du projet | Ce que Basilisk implémente à la révision citée | Ce qu'un objectif propriétaire fait nécessairement |
| Analyse statique | Une interprétation, propre à une version, d'une image applicative | Une mesure au banc, le comportement du bootloader, les chemins non examinés |
| Simulateur | Le comportement de notre modèle et de notre contrôleur dans les conditions exercées | Une confirmation indépendante de la source qui a servi à écrire le modèle |
| Travaux publics antérieurs | Les observations ou l'interprétation publiées par leur auteur | Une nouvelle vérification par ce projet |

Un conflit reste visible. Une image statique plus récente n'efface pas une trace observée plus ancienne, et un simulateur ne peut pas trancher leur désaccord en répétant l'une des deux parties.

## Corpus

- Sony FE 24–105 mm F4 G OSS : les captures de banc du projet dans `traces/` ; aucune analyse privée de firmware Sony n'est utilisée ici.
- Samyang AF 135 F1.8 FE : des captures réelles, dont le firmware 1.05 ; une analyse statique de l'application 1.06. Les onze autres images Samyang apportent des constats statiques, leurs versions sont listées dans `samyang.md` § 1.
- Tamron F051 et six autres modèles : analyse statique de l'application seulement ; la liste des modèles et des versions est dans `tamron.md` § 1. Le faux F051 est une preuve dérivée.
- Les autres combinaisons objectif/boîtier relèvent des captures publiques, explicitement attribuées, de `protocol.md`, pas du relevé de banc de Basilisk.

## Ce que publie cette édition

L'interface sur le fil : contacts, structure des trames, tailles des messages, champs qui ont un sens, dépendances temporelles, séquencement, comportement de refus, acquittements, conclusions sur les effets persistants et points non résolus. Les constats statiques restent étiquetés. Les champs qui ont un sens d'interface indépendant peuvent comprendre un identifiant, une version, un masque ou une plage décodée ; les blocs opaques extraits sont omis.

Le réglage M1/M2 restreint du Samyang AF 135 est conservé parce que c'est une fonction d'interopérabilité implémentée. Ses limites de modèle et de version, son écriture persistante, ses effets de bord transitoires et l'exigence d'une relecture restent explicites. Les autres catalogues de commandes de réglage usine, les cartes mémoire, les algorithmes de calibration, les recettes d'effacement et les procédures d'entrée en mise à jour du firmware sont omis.

Aucune image de firmware propriétaire, aucun désassemblage, aucune décompilation, aucun extrait exécutable ni aucun fichier d'analyse privé n'accompagne cette référence. Le texte public énonce avec ses propres mots les conclusions nécessaires à la frontière. Les preuves privées restent chez le mainteneur ; un lecteur peut voir où une conclusion n'est pas reproductible de façon indépendante à partir du corpus public.

## Les captures originales restent originales

Les onze fichiers de `traces/` sont conservés **à l'octet près**, avec leurs empreintes SHA-256 et leurs nombres de lignes dans [leur manifeste](traces/manifest.json). Ils consignent des observations faites à travers la monture, réponses constantes et octets non décodés compris. Ce ne sont pas des blocs binaires copiés d'une image applicative. Les garder entiers préserve les sommes de contrôle des trames, les citations et la possibilité de trouver plus tard une meilleure interprétation.

C'est un choix éditorial explicite, pas une règle selon laquelle tout ce qui est observé sur un fil serait automatiquement publiable. Aucune capture privée brute ni aucun export d'atelier supplémentaire n'a été ajouté. Les quatre captures historiques de `4_Firmware/traces/` sont aussi citées ; elles ont été faites en mode service et restent à leur emplacement actuel. Filtrer cette documentation ne prétend pas avoir assaini les données de test du firmware ni l'historique complet du dépôt.

## Sources publiques

Les documents conservent l'attribution suivante :
   - le Google Doc « Sony E Mount Lens Protocol » (bostwickenator, Entropy512) :
     `https://docs.google.com/document/d/1iw54nzrF0bzQgLINpcP9F8Odd0N5cd7LjlwCDPTNZK0/edit`
     (`protocol.md` § 1.1, § 10) ;
   - weiziqian, `https://github.com/weiziqian/E-mount-protocol-RE` (`protocol.md`), et les pages de
     ce dépôt que les documents nomment sous `https://github.com/weiziqian/E-mount-protocol-RE/blob/main/` :
     `docs/frame_format.md`, `docs/msg_0x01.md`, `docs/msg_0x0A.md` (`protocol.md`),
     `docs/msg_0x19.md`, `docs/msg_0x4C.md`, `docs/msg_0x5A.md` (`tamron.md`) ;
   - LexOptical : l'émulateur `https://github.com/LexOptical/E-Mount` et les captures NEX-7
     `https://github.com/LexOptical/E-Mount-Traffic-Samples`, citées fichier par fichier sous
     `https://github.com/LexOptical/E-Mount-Traffic-Samples/blob/master/`
     (`nex7-sony-28-70mm-at-70mm.txt`, `nex7-sony-55mm-init.txt`, `nex7-clocks-and-sync-lines.txt`,
     `nex7-voigtlander-15mm-f4.5-inf.txt`, `nex7-voigtlander-15mm-4.5-30cm-to-inf.txt`,
     `nex7-zeiss-28mm-at-2.8-init.txt`) (`protocol.md`) ;
   - le fil d'Entropy512 `https://www.dpreview.com/forums/thread/3872069`, ses outils
     `https://github.com/Entropy512/emount_tools` et son décodeur
     `https://github.com/Entropy512/libsigrokdecode` (`protocol.md` § 10) ;
   - les captures d'analyseur logique `https://github.com/EliasOenal/sigrok-dumps/tree/master/lens_mounts/sony_emount`
     (`protocol.md` § 10) ;
   - ExifTool, `https://exiftool.org`, pour les noms d'objectifs (`samyang.md` § 1.1, `tamron.md` § 1.1).

   `protocol.md` § 10 nomme aussi, sans URL, le sujet du forum Dyxum où Leegong a publié les
   tailles des messages. `protocol.md` § 10 dit ce que chacune de ces sources a publié en premier, et ce
   que ce projet y ajoute.


