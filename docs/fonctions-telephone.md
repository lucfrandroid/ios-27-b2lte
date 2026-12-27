# Galaxy S10 sous iOS 27 : ce qui marche, ce qui manque

27 décembre 2026, d'après `boot-hw69`. « Marche » veut dire vu ou mesuré sur le téléphone.

## ✅ Marche

- **Base :** démarrage, tactile, luminosité à la main et automatique, vibrations, boutons, niveau de batterie, heure.
- **Données :** tout reste après un redémarrage. Installation d'apps `.ipa` par USB.
- **Internet :** Wi-Fi, Safari, téléchargements, vidéo décodée par la puce (H.264 ; HEVC écrit mais éteint, VP9 à écrire, AV1 impossible sur cette puce).
- **Capteurs :** rotation automatique et accéléromètre, lumière. Gyroscope et boussole : écrits, à vérifier.
- **Son :** stéréo, micro, Dictaphone, écouteurs Bluetooth.
- **Images :** fonds d'écran, icônes, horloge, widgets (dès le démarrage), Photos, Fichiers, Réglages.
- **Caméra arrière :** aperçu aux bonnes proportions, zoom 1x et 2x, photo.

## Ce qui reste, du plus important au moins important

🔄 en cours, 🟡 marche à moitié, ⬜ pas commencé, ❌ écarté.

### 1. Pour s'en servir tous les jours

| N° | Fonction | État | Où on en est | Effort |
|---|---|---|---|---|
| 1 | Fluidité et jeux 3D | 🔄 | la plupart des scènes à 58 images/s ; particules 22, planète 33 ; bords lissés et textures au loin corrigés | continu |
| 2 | Vraie veille (batterie) | 🔄 | hw69 : panique pendant l'endormissement, message enfin lu : un cœur prévient un autre cœur dont les signaux sont déjà coupés ; correction en cours | environ une semaine |
| 3 | Données mobiles (4G) | 🔄 | hw64 : premier démarrage du modem, son logiciel est accepté et tourne, puis il est éteint ; reste à lui parler | 4 à 8 semaines |
| 4 | GPS | ⬜ | incertain, programme fermé de Broadcom | 10 jours ou plus |
| 5 | Carte SD | 🔄 | hw69 : iOS crée le disque et reconnaît l'exFAT, lecture à 5,8 Mo/s ; il ne demande pas encore le montage, donc absente de Fichiers | 3 à 5 jours |
| 6 | Filmer, qualité des photos | 🟡 | filme, mais une image dure plusieurs secondes et le son est bruité ; mis de côté | 1 à 3 semaines |
| – | Charge sous iOS | 🟡 | hw64 : le chargeur ne se coupe plus (vu 7 min), température lue ; sur le port du Mac, la batterie baisse encore dès que le téléphone travaille | mur à essayer |

### 2. Pour un téléphone complet

| N° | Fonction | État | Où on en est | Effort |
|---|---|---|---|---|
| 7 | SMS | ⬜ | probable, après la 4G | 1 à 3 semaines |
| 8 | Appels | ⬜ | incertain, dépend de l'opérateur | des mois, peut échouer |
| 9 | Partage de connexion | ⬜ | après la 4G : sans elle, rien à partager | pas estimé |
| 10 | Caméra avant | ⬜ | faisable | plusieurs jours |
| 11 | Code de verrouillage | ⬜ | pas essayé | inconnu |
| 12 | Écran éteint contre l'oreille | ⬜ | même puce que la rotation, qui marche | quelques jours |
| 13 | Équilibre de la stéréo | 🔄 | haut-parleur du haut monté de 6 dB (hw57), à écouter | presque fini |

### 3. En plus

| N° | Fonction | État | Où on en est | Effort |
|---|---|---|---|---|
| 14 | Puce photo (ISP) | ⬜ | incertain, bibliothèque fermée de Samsung ; la vitesse et les couleurs passent avant | 4 à 8 semaines |
| 15 | Grand-angle, téléobjectif | ⬜ | après la caméra avant | pas estimé |
| 16 | AirDrop | ⬜ | incertain, à étudier | inconnu |

### 4. Petits défauts

| N° | Fonction | État | Où on en est |
|---|---|---|---|
| 17 | Capture d'écran par les boutons | ⬜ | iOS ne réagit pas aux boutons |
| 18 | Vignettes de Plans, contenu de Météo | 🟡 | à revérifier |
| 19 | Noms des apps au démarrage | 🟡 | arrivent un par un |
| 20 | Clic du clavier | ⬜ | muet |
| 21 | Lampe torche | 🟡 | panneau lent au début |

### Écarté

| Fonction | Pourquoi |
|---|---|
| ❌ App Store, compte Apple | il faudrait imiter les certificats d'Apple |
| ❌ Empreinte digitale | iOS exige la puce de sécurité d'Apple |
| ❌ NFC, Apple Pay | iOS attend une autre puce |
| ❌ Le 8ᵉ cœur du processeur | le 7ᵉ marche (hw57) ; le 8ᵉ sert au stockage, il faudrait d'abord un pilote direct |

**Appels d'urgence :** ne jamais compter sur ce téléphone.

Le détail technique est dans [etat-ios-s10.md](etat-ios-s10.md).
