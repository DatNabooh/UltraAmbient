# UltraAmbient

**[English](README.md)**

Remplit les bandes noires latérales des **écrans ultrawide** (21:9, 32:9 : 2560×1080, 3440×1440, 3840×1600, 5120×1440, 5120×2160…) avec un **éclairage d'ambiance** calculé en temps réel à partir du jeu affiché au centre, comme l'extension *Ambient light for YouTube*, mais pour n'importe quel jeu ou application.

![UltraAmbient en jeu sur un écran 32:9](docs/ingame.jpg)

| | |
|---|---|
| **Sans** | ![Sans UltraAmbient](docs/before.jpg) |
| **Avec** | ![Avec UltraAmbient](docs/after.jpg) |

<sub>Photos d'un écran 32:9 en 5120×1440 avec un jeu en 16:9. La lumière sur le mur vient des LED de l'écran lui-même et apparaît sur les trois photos.</sub>

- Un seul `.exe` de ~240 Ko. Pas d'installation, aucune dépendance (Windows 10 2004+ / Windows 11).
- Tout le traitement d'image est fait par le GPU. Le CPU est à ~0 % sur une image fixe et sous 1 % du CPU total pendant un jeu, pour ~45 Mo de RAM. Le GPU est libéré après 15 s d'inactivité.
- Aucune injection ni hook dans le jeu : compatible avec les anti-cheats.
- Interface en français et en anglais (suit la langue de Windows, modifiable dans le menu).

## Téléchargement

Récupère `UltraAmbient.exe` dans les [Releases](../../releases). Chaque version est **compilée par GitHub Actions directement depuis ce code source**, avec sa somme SHA-256 et un lien vers le journal de compilation. Tu peux aussi [le compiler toi-même](#compilation).

## Utilisation

1. Lance `UltraAmbient.exe`. Une icône apparaît dans la zone de notification.
2. Lance ton jeu en **plein écran fenêtré / sans bordure** (borderless).
3. Les bandes s'allument automatiquement et s'éteignent quand tu reviens sur le bureau.

| Action | Effet |
|---|---|
| **Ctrl+Alt+F12** | Activer / désactiver |
| Double-clic sur l'icône | Activer / désactiver |
| Clic droit sur l'icône | Menu des réglages |

### Cas gérés automatiquement
- **Jeu plein écran qui dessine ses propres bandes noires** (le jeu remplit l'écran mais affiche une image 16:9 au centre) : le format est **détecté automatiquement** (16:9, 16:10, 4:3, 3:2, 5:4, 21:9…), quelle que soit la résolution. La détection exige des bords nets à la position exacte d'un format standard, donc une scène sombre ne fait jamais « manger » l'image par les bandes.
- **Fenêtre de jeu sans bordure plus étroite que l'écran** (ex. 2560×1440 sur un 5120×1440), centrée ou non : les bandes suivent la position exacte de la fenêtre.
- **Vidéo plein écran** dans le navigateur (YouTube F11, etc.) : fonctionne aussi. Les **contrôles du lecteur** qui s'étendent dans les bandes (barre de progression, temps, titre, boutons) restent **visibles par-dessus la lumière**, tout comme l'interface d'un jeu dessinée à cet endroit.
- **Plusieurs écrans** : l'écran le plus large est choisi par défaut. L'éclairage reste actif quand tu cliques sur un autre écran, tant que le jeu est visible.

## Réglages (clic droit)

| Réglage | Description |
|---|---|
| Format du jeu | `Auto` (recommandé) ou forcé : 16:9, 16:10, 4:3, 21:9 |
| Intensité | Luminosité du reflet |
| Saturation | Vivacité des couleurs |
| Réactivité | Vitesse de suivi des couleurs (`Instantanée` = aucun lissage) |
| Étendue du reflet | Quelle part de l'image du jeu est prolongée dans les bandes |
| Dégradé vers les bords | Assombrissement vers les bords extérieurs de l'écran |
| Fréquence max | 30 / 60 / 120 / 144 / 240 mises à jour par seconde |
| Écran | Auto ou écran précis |
| Toujours actif | Éclairage actif même sans appli plein écran au premier plan |
| Langue | Auto / English / Français |
| Lancer au démarrage de Windows | Ajoute/retire une entrée de démarrage (utilisateur courant) |

Les paramètres sont dans `%APPDATA%\UltraAmbient\settings.ini`. Tu peux modifier ce fichier puis utiliser *Recharger les paramètres* dans le menu. Clés supplémentaires : `BlackThreshold` (seuil de noir pour la détection), `ExcludeFromCapture` (1 = bandes invisibles dans les captures/streams), `DebugLog` (1 = journal `log.txt`).

## Est-ce sûr ?

Tout le programme tient dans un seul fichier C++ ([src/main.cpp](src/main.cpp), ~1300 lignes), facile à auditer. En résumé :

- **Aucun accès réseau.** Pas de télémétrie, pas de vérification de mise à jour, pas de socket.
- **Pas de droits administrateur**, pas de pilote, pas de service, pas d'injection de DLL, aucune lecture de la mémoire d'autres processus.
- Il **écrit** uniquement `%APPDATA%\UltraAmbient\settings.ini` (plus `log.txt` si le journal de debug est activé) et, seulement si tu coches *Lancer au démarrage de Windows*, une valeur sous `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
- Il **lit** l'écran via l'[API Desktop Duplication](https://learn.microsoft.com/windows/win32/direct3ddxgi/desktop-dup-api) officielle de Windows, la même qu'OBS et Discord. Les images restent en mémoire GPU. Seules 6 lignes de pixels sont relues par le CPU, 5 fois par seconde, pour détecter les bandes noires. Rien n'est jamais enregistré ni envoyé.
- Les exécutables publiés sont compilés publiquement par [GitHub Actions](.github/workflows/build.yml), avec leur SHA-256.

## Limites
- **Plein écran exclusif** : impossible à couvrir, car Windows interdit d'afficher quoi que ce soit par-dessus. Choisis *fenêtré sans bordure / borderless* dans les options du jeu.
- **Fenêtres avec barre de titre** : pas détectées automatiquement, pour que les fenêtres normales ne déclenchent rien. Utilise le mode sans bordure, ou *Toujours actif* avec un format forcé.
- Les bandes sont volontairement **exclues des captures d'écran et des streams** (OBS, Discord…). C'est aussi ce qui permet à la détection automatique de voir les vraies bandes noires en dessous. Mets `ExcludeFromCapture=0` pour les inclure, mais la détection se fige alors une fois les bandes affichées, et les contrôles du lecteur ne s'affichent plus par-dessus la lumière.
- En **HDR**, l'image capturée est convertie en SDR : les couleurs du reflet restent justes mais un peu moins lumineuses que le jeu.

## Compilation
Prérequis : Visual Studio 2022 ou plus récent (ou les Build Tools) avec la charge de travail « Développement Desktop en C++ ».

```
build.bat
```

Produit `UltraAmbient.exe` avec le CRT en statique, donc aucune DLL à fournir. `tools\make_icon.ps1` régénère l'icône.

## Fonctionnement
1. **Capture** : DXGI Desktop Duplication. L'image reste sur le GPU et n'est traitée que si les zones modifiées touchent la zone du jeu.
2. **Réduction** : copie de la zone du jeu, puis mipmaps GPU (ex. 2560×1440 → 160×90) filtrées en lumière linéaire (sRGB).
3. **Flou** : gaussien séparable, plus un second niveau très diffus (40×23) pour le lointain.
4. **Lissage temporel** : moyenne exponentielle indépendante du framerate.
5. **Rendu** : deux fenêtres overlay transparentes aux clics et jamais activées. Elles prolongent en miroir le bord de l'image, avec un flou qui augmente en s'éloignant du jeu, un suréchantillonnage bicubique et un tramage anti-banding.
6. **Détection des bandes** : 6 lignes de pixels relues toutes les 200 ms (~120 Ko). Possible grâce à `WDA_EXCLUDEFROMCAPTURE`, qui cache les bandes à la capture elle-même.
7. **Contrôles par-dessus** : pour la même raison, le programme voit ce que l'application dessine sous les bandes (normalement du noir). Ces pixels sont superposés à la lumière comme leur propre couverture sur fond noir (`ui + lumière × (1 − couverture)`), ce qui garde les contrôles du lecteur visibles. Les mises à jour dues au rendu des bandes elles-mêmes sont reconnues et ignorées : aucun coût quand rien ne change.

## Licence
[MIT](LICENSE)
