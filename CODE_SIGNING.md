# Code signing policy — Politique de signature

À partir de la version 0.2.0, les fichiers Windows publiés de JSG Guitar sont signés avec un certificat
**Certum Open Source Code Signing** délivré à **Jérôme Soler**, auteur du projet.
Éditeur affiché par Windows : « Open Source Developer JEROME SOLER ». La préversion 0.1.0 n'est pas signée.

From version 0.2.0 on, released Windows binaries are signed with a **Certum Open Source Code Signing** certificate
issued to **Jérôme Soler**, the author of this project. The 0.1.0 pre-release is not signed.

## Ce qui est signé

Les fichiers Windows publiés dans les [Releases](https://github.com/Acide33/JSG-Guitar/releases) de ce dépôt :
- `JSG Guitar.exe` (le logiciel) ;
- `JSG Guitar.vst3` (le plug-in VST3) ;
- `JSG Guitar Setup.exe` (l'installateur) et le désinstalleur.

`WebView2Loader.dll` est fourni et signé par Microsoft.

## Comment c'est signé

1. Le logiciel et le plug-in sont compilés à partir du code de ce dépôt, par GitHub Actions
   ([.github/workflows/compilation.yml](.github/workflows/compilation.yml)) ou par l'auteur.
2. L'auteur récupère le résultat (`a-signer-certum` pour GitHub Actions) et lance `installateur/signer_installateur.bat` sur son PC :
   le script signe le logiciel et le plug-in, fabrique l'installateur, puis le signe à son tour.
3. La clé privée reste dans le service cloud de Certum (SimplySign). Elle n'est ni sur GitHub ni sur un ordinateur,
   et chaque séance de signature demande un code à usage unique.
4. Les signatures sont horodatées (SHA-256) : elles restent valides après l'expiration du certificat.

Ce certificat ne sert qu'à des logiciels open source.

## Vérifier une signature

Clic droit sur le fichier > **Propriétés** > **Signatures numériques** : le signataire doit être
« Open Source Developer JEROME SOLER ».

## Confidentialité — Privacy policy

This program will not transfer any information to other networked systems unless specifically requested
by the user or the person installing or operating it.

JSG Guitar ne transmet aucune information sur Internet : pas de compte, pas de statistiques, pas de
mise à jour automatique. En détail :
- le son, les réglages, les presets et les enregistrements restent sur l'ordinateur ;
- l'interface est servie par JSG Guitar lui-même, sur l'adresse locale 127.0.0.1, inaccessible depuis
  les autres ordinateurs ;
- un lien vers le site du groupe ou une page web ne s'ouvre que si vous cliquez dessus, dans votre navigateur ;
- l'interface s'affiche avec le moteur web de Windows (Microsoft Edge WebView2) ou de macOS (WebKit),
  soumis aux règles de confidentialité de Microsoft et d'Apple.

## Signaler un problème

Ouvrez une [Issue](https://github.com/Acide33/JSG-Guitar/issues) ou écrivez via [jeromesolergroup.com](https://jeromesolergroup.com).
