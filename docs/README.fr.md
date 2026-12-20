# GTAVI Master pour vodka

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | **Français** | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Un trainer solo pour GTA VI sous Windows x64, qui fonctionne avec les runners [vodka](https://github.com/skuza-oss/vodka) (larp) et [VIctory](https://github.com/Marvisak/VIctory). Il cible le build Scarlett `1.0.2.1`. C’est un fork de [oakboat/gta6master](https://github.com/oakboat/gta6master), adapté à vodka.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Si le trainer a rendu votre partie plus amusante, offrez-moi un café. Ça aide à continuer les mises à jour. Merci beaucoup pour votre soutien ! ❤️</p>

<p align="center">
  <img src="images/menu-favorites.png" alt="Favoris" width="49%">
  <img src="images/menu-vehicle.png" alt="Véhicule" width="49%">
</p>

## Démarrage rapide

1. Lancez `vodka.exe` et chargez le mode Histoire.
2. Lancez `gta6master.exe`. Gardez `gta6master.dll` et `gta6master-cli.exe` dans le même dossier.
3. Le trainer s’injecte automatiquement dans `vodka.exe`. Pour choisir une fenêtre vous-même, désactivez **Options > Injecter automatiquement dans vodka.exe**, sélectionnez la fenêtre et cliquez sur **Injecter la DLL**.
4. En jeu, appuyez sur **Inser** (Insert) ou **Début** (Home) pour ouvrir le menu. Appuyez sur **Échap** ou cliquez sur **X** pour le fermer.
5. Pour retirer le trainer sans fermer le jeu, cliquez sur **Décharger la DLL** ou fermez simplement `gta6master.exe`. Fermer le loader décharge le trainer de tous les jeux dans lesquels il l’a injecté.

Injectez dans `vodka.exe`, pas dans `vodka-launcher.exe`. Tant que le menu est ouvert, le jeu ne lit plus le clavier ni la souris.

## Nouveautés de ce fork

- **Recherche.** Tapez dans la zone **Rechercher (Ctrl+F)** en haut du menu pour trouver n’importe quelle option dans n’importe quel onglet. Les cases à cocher se basculent directement dans les résultats ; les autres résultats ouvrent leur onglet et mettent le contrôle en évidence. Cliquez dans la zone vide pour voir vos recherches récentes.
- **Favoris.** Cliquez sur l’étoile ☆ à côté d’une option pour l’ajouter aux favoris. Un onglet **Favoris** apparaît dès que vous en avez au moins un. Faites glisser un favori par sa poignée, ou utilisez ses flèches, pour changer l’ordre.
- **Activer les favoris au démarrage.** Dans l’onglet Favoris, cochez **Activer automatiquement les options favorites au démarrage du trainer**. Une fois le jeu prêt, vos favoris s’activent un par un. Ils s’activent dans l’ordre de la liste ; désactivez le bouton ▶ d’un favori pour le laisser désactivé au démarrage.
- **Injection automatique.** Le loader s’injecte dans `vodka.exe` dès qu’il le trouve. Il attend que le jeu tourne depuis environ 15 secondes. Si vous déchargez le trainer à la main, il n’est pas réinjecté dans la même fenêtre de jeu.
- **Pause pendant que le menu est ouvert.** Activez **Options > Mettre le jeu en pause (Échap) avant d’afficher le trainer** dans le loader. Ouvrir le trainer avec son raccourci appuie d’abord sur Échap dans le jeu, et fermer le menu appuie de nouveau sur Échap pour reprendre. Utilisez-le seulement quand le jeu n’est pas déjà en pause, sinon Échap le relance.
- **Discret après l’injection.** Le loader se range dans la zone de notification (les icônes près de l’horloge) une fois le trainer injecté. Cliquez sur son icône pour le rouvrir, ou faites un clic droit dessus pour fermer le loader. Désactivez ce comportement avec **Options > Réduire le loader après l’injection**.
- **Démarrage depuis le dossier de mods de vodka.** Activez **Options > Garder une copie dans le dossier de mods de vodka** dans le loader et le trainer démarre avec le jeu, sans `gta6master.exe`. Le loader trouve lui-même vodka s’il est lancé, sinon il demande son dossier. Il met la copie à jour à chaque démarrage : ouvrez-le de temps en temps pour obtenir les nouvelles versions. Un trainer désactivé dans vodka reste désactivé. Désactivez l’option pour retirer la copie.
- **Manette.** Maintenez **RT (R2)** et appuyez sur **croix directionnelle gauche** pour ouvrir ou fermer le menu. La croix directionnelle parcourt le menu, **A (×)** sélectionne et **B (○)** revient en arrière ou ferme le menu, **LB / RB (L1 / R1)** changent d’onglet, **Y (△)** ajoute ou retire l’élément sélectionné des favoris. Sur un curseur, la croix gauche / droite modifie la valeur. Désactivez ce raccourci dans **Paramètres**.
- **Mises à jour automatiques.** Au démarrage, le loader cherche une nouvelle version sur GitHub, affiche les nouveautés et demande avant de l’installer. Il vérifie le téléchargement, décharge le trainer, remplace ses fichiers et redémarre. Désactivez-les avec **Options > Rechercher les mises à jour au démarrage**, ou vérifiez à la main avec **Options > Rechercher les mises à jour maintenant**. Une version refusée n’est plus proposée au démarrage.
- **Plus de langues.** Anglais, chinois simplifié, allemand, français, espagnol, italien, portugais du Brésil, néerlandais, japonais et arabe.
- **Déchargement à la fermeture.** Fermer `gta6master.exe` décharge le trainer des jeux dans lesquels il l’a injecté.
- **Icône du trainer.** Les programmes utilisent l’icône de GTA VI avec un badge « T » rouge.
- Les touches du menu évitent les raccourcis F5–F10 de vodka : **Insert**/**Home** ouvrent le menu et **End** téléporte au point de passage. Vous pouvez les changer dans **Paramètres**.
- Case **Mode dieu** dans l’onglet **Joueur**, et **Munitions infinies (toutes les armes)** dans l’onglet **Armes**.

## Fonctionnalités

| Onglet | Points forts |
| --- | --- |
| Joueur | Mode dieu, santé et armure, endurance illimitée, niveau de recherche et jamais recherché, course rapide, invisibilité, pas de ragdoll, mort en un tir, pistolet de téléportation |
| Véhicule | Apparition parmi 329 modèles par catégorie, avec favoris et récents, peinture (couleur principale et secondaire), réparation et réparation automatique, boost, nitro, pneus pare-balles, carburant infini, portes, phares, extras |
| Armes | Obtenir et équiper des armes, collections d’armes, recharge et munitions infinies |
| Cheats du jeu | Les cheats du jeu lui-même, combinables : pas de dégâts de chute, munitions incendiaires, fusil à pompe explosif, filtres d’écran, argent, armure, parachute, heure et météo, véhicules de cheat |
| Téléportation | Téléportation au point de passage et automatique, lieux enregistrés, coordonnées, annulation de téléportation |
| Monde | Heure et météo, vitesse du jeu (0.1x-2x), densité de la circulation et des piétons, panne de courant, actions sur la zone proche |
| Progression | Rangs du personnage, profil criminel et score, relation (les deux peuvent être verrouillés), argent et dépôts bancaires BuckMe |
| Scripts | Vos propres onglets et automatisations Lua |
| Paramètres | Langue, touches du menu et touche du point de passage, compteur de vitesse en surimpression et unité, journal |

Le noclip n'est pas inclus : dans le runner vodka, il faisait planter le jeu ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Utilisez plutôt le noclip du mod [Kerosene](https://github.com/ACDevkit/Kerosene).

L’interface est disponible en anglais, chinois simplifié, allemand, français, espagnol, italien, portugais du Brésil, néerlandais, japonais et arabe. Par défaut, elle suit la langue d’affichage de Windows et se rabat sur l’anglais. Pour en choisir une autre, utilisez **Langue** dans le loader. Votre choix, vos favoris et vos paramètres sont enregistrés pour votre compte Windows.

## Scripts Lua

Placez des fichiers `.lua` dans `%LOCALAPPDATA%\gta6master\scripts` puis cliquez sur **Recharger les scripts** dans l’onglet **Scripts**. Les scripts peuvent ajouter des onglets, basculer les options du trainer, appeler les Natives du jeu et lire la mémoire. Voir la [référence Lua](lua-scripting.md) (en anglais) et les [exemples](../examples/).

## Ligne de commande

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Dépannage

- Les journaux se trouvent dans `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. La section **Journal** de l’onglet **Paramètres** affiche les derniers messages.
- Si des options restent grisées, le jeu est encore en chargement. Patientez un instant. Le trainer réessaie pendant quelques minutes après l’injection.
- Beaucoup de fonctionnalités n’ont pas été entièrement testées en jeu. Signalez tout ce qui ne fonctionne pas correctement.

## Compilation

Il faut Visual Studio avec la charge de travail « Développement Desktop en C++ » et CMake 3.24 ou plus récent.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Les programmes sont générés dans `build\bin\Release`. GitHub Actions construit aussi un ZIP Release à chaque push sur `main`.

## Crédits

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** d’oakboat et ses contributeurs est le trainer d’origine. Presque tout ici vient de ce projet. Pensez à lui donner une étoile et à le soutenir.
- **[vodka](https://github.com/skuza-oss/vodka)** et **[VIctory](https://github.com/Marvisak/VIctory)** sont les runners avec lesquels le trainer fonctionne.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** et **[Lua](https://www.lua.org/)** sont utilisés sous leurs propres licences, incluses dans le ZIP de la release.

## Astuce : la fin heureuse

GTA VI a une fin heureuse, **Two Years Later** (Deux ans plus tard), où Jason et Lucia survivent et restent ensemble avec leur fils. Spoilers sur la fin de l’histoire ci-dessous.

<details>
<summary>Comment obtenir la fin <b>Two Years Later</b></summary>

**1. Avant la dernière mission**

| Condition | Requis | Dans le trainer |
| --- | --- | --- |
| Relation | 🔥 Niveau maximum (4/4) | Onglet **Progression** : réglez **Points de relation** sur 100, cliquez sur **Définir**, puis activez **Verrouiller la relation** |
| Profil criminel de Jason | Professionnel | Onglet **Progression**, **Jason** : choisissez **Professionnel** dans **Profil de Jason**, puis activez **Verrouiller le profil de Jason** |
| Profil criminel de Lucia | Professionnel | Onglet **Progression**, **Lucia** : choisissez **Professionnel** dans **Profil de Lucia**, puis activez **Verrouiller le profil de Lucia** |
| Épargne familiale BuckMe | 2 000 000 $ | Onglet **Progression**, **Argent et avantages** : déposez l’argent, puis transférez-le vers l’épargne familiale dans le jeu |

L’argent doit être sur l’épargne familiale. L’argent des comptes personnels ne compte pas.

**2. Choix dans la mission finale**

1. Tirez sur Méndez et refusez son marché.
2. Sur le pont, choisissez **Swim for It** (Fuir à la nage).
3. Quand **Exit** (Sortir) apparaît, sortez de la voiture avec Lucia avant la fin du temps.
4. Jason doit sortir sans arme.

**3. Que se passe-t-il dans la fin heureuse ?**

Jason est arrêté et Lucia s’enfuit. Deux ans plus tard, elle utilise l’argent pour lui rendre sa liberté, et ils repartent ensemble avec leur fils.

Si vous avez déjà terminé l’histoire, vous n’avez pas forcément besoin de recommencer. Après le générique, vous pouvez encore améliorer les profils criminels et mettre de l’argent de côté. Le niveau de relation reste toutefois figé, il faudra donc peut-être une sauvegarde plus ancienne.

</details>
