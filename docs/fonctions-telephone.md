# Galaxy S10 sous iOS 27 : ce qui marche, ce qui manque

26 décembre 2026, d'après `boot-hw49`. « Marche » veut dire vu ou mesuré sur le téléphone.

## ✅ Marche

- **Base :** démarrage, tactile, luminosité à la main et automatique, vibrations, boutons, niveau de batterie, heure.
- **Données :** tout reste après un redémarrage. Installation d'apps `.ipa` par USB.
- **Internet :** Wi-Fi, Safari, téléchargements, vidéo décodée par la puce (H.264).
- **Son :** haut-parleur du bas, micro, Dictaphone, écouteurs Bluetooth.
- **Images :** fonds d'écran, icônes, horloge, widgets, Photos, Fichiers, Réglages.
- **Caméra arrière :** aperçu aux bonnes proportions, zoom 1x et 2x, photo.

## Ce qui reste, du plus important au moins important

🔄 en cours, 🟡 marche à moitié, ⬜ pas commencé, ❌ écarté.

### 1. Pour s'en servir tous les jours

| N° | Fonction | État | Où on en est | Effort |
|---|---|---|---|---|
| 1 | Fluidité et jeux 3D | 🔄 | trop lent dans les scènes lourdes ; bords non lissés ; textures au loin qui font des vagues | continu |
| 2 | Filmer | 🔄 | plantage corrigé, à essayer | presque fini |
| 3 | Rotation automatique, accéléromètre, gyroscope | 🔄 | l'accéléromètre répond et iOS voit le téléphone tourner (hw52), à essayer | presque fini |
| 4 | Vraie veille (batterie) | ⬜ | faisable par étapes | environ une semaine |
| 5 | Qualité des photos : couleurs, format, vitesse | 🔄 | images brutes préparées par la puce, puis couleurs | 1 à 3 semaines |
| 6 | Données mobiles (4G) | ⬜ | faisable, un S20 le fait | 4 à 8 semaines |

### 2. Pour un téléphone complet

| N° | Fonction | État | Où on en est | Effort |
|---|---|---|---|---|
| 7 | SMS | ⬜ | probable, après la 4G | 1 à 3 semaines |
| 8 | Appels | ⬜ | incertain, dépend de l'opérateur | des mois, peut échouer |
| 9 | Partage de connexion | ⬜ | après la 4G : sans elle, rien à partager | pas estimé |
| 10 | Caméra avant | ⬜ | faisable | plusieurs jours |
| 11 | Code de verrouillage | ⬜ | pas essayé | inconnu |
| 12 | Écran éteint contre l'oreille | ⬜ | même puce que la rotation | après le n° 3 |
| 13 | Stéréo | 🔄 | écrite, à essayer | presque fini |

### 3. En plus

| N° | Fonction | État | Où on en est | Effort |
|---|---|---|---|---|
| 14 | Puce photo (ISP) | ⬜ | incertain, bibliothèque fermée de Samsung ; le n° 5 passe avant | 4 à 8 semaines |
| 15 | Grand-angle, téléobjectif | ⬜ | après la caméra avant | pas estimé |
| 16 | GPS | ⬜ | incertain, programme fermé de Broadcom | 10 jours ou plus |
| 17 | Carte SD | ⬜ | faisable | 3 à 5 jours |
| 18 | AirDrop | ⬜ | incertain, à étudier | inconnu |

### 4. Petits défauts

| N° | Fonction | État | Où on en est |
|---|---|---|---|
| 19 | Capture d'écran par les boutons | ⬜ | iOS ne réagit pas aux boutons |
| 20 | Vignettes de Plans, contenu de Météo | 🟡 | à revérifier |
| 21 | Noms des apps au démarrage | 🟡 | arrivent un par un |
| 22 | Clic du clavier | ⬜ | muet |
| 23 | Lampe torche | 🟡 | panneau lent au début |

### Écarté

| Fonction | Pourquoi |
|---|---|
| ❌ App Store, compte Apple | il faudrait imiter les certificats d'Apple |
| ❌ Empreinte digitale | iOS exige la puce de sécurité d'Apple |
| ❌ NFC, Apple Pay | iOS attend une autre puce |
| ❌ Les 2 derniers cœurs du processeur | le 7ᵉ est écrit, à essayer (hw54) ; le 8ᵉ sert au stockage, il faut d'abord un pilote direct |

**Appels d'urgence :** ne jamais compter sur ce téléphone.

Le détail technique est dans [etat-ios-s10.md](etat-ios-s10.md).
