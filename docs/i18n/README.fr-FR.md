# OpenMailStudio — Visionneuse OST et PST et convertisseur OST vers PST gratuits

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · **Français** · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio est une visionneuse de courriels et un convertisseur OST vers PST **entièrement gratuits et open source** pour Windows x64. Ouvrez vos fichiers OST, PST, MSG et EML hors ligne, sans Outlook, sans connexion à une boîte mail et sans envoi de fichiers.

[Confidentialité](../../store/windows/privacy.md) · [Signaler un problème](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ Soutenir OpenMailStudio par un don facultatif · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![Aperçu HTML](../../docs/screenshots/02-message.png)

## Puis-je ouvrir un fichier OST ou une ancienne sauvegarde PST après la suppression de mon compte Exchange ?

Oui. Ouvrez directement une copie locale sans Outlook ni le compte d’origine. Les formats pris en charge comprennent les fichiers OST Unicode (dont la v36 avec des pages de 4 Kio) et PST Unicode (v23 avec des pages de 512 octets). Les anciens PST ANSI et les messages conservés uniquement sur le serveur sont inaccessibles.

Aucun quota ne limite le nombre de messages exportés. Chaque pièce jointe est limitée à 150 Mio. [Tests de recherche et d’exportation (en anglais)](../verification.md#what-did-the-tests-show) · [Conversion en ligne de commande avec OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## Premiers pas

Décompressez tout le ZIP et lancez **OpenMailStudio.exe**. L’interface nécessite Microsoft Edge WebView2 Runtime. Conservez une sauvegarde et ouvrez une copie de votre archive. Les captures montrent l’interface anglaise avec des données fictives.

## Toutes les fonctions sont-elles gratuites ?

Oui. Toutes les fonctions sont gratuites et nous ne prévoyons pas de les rendre payantes. Il n’y a ni période d’essai, ni déblocage payant, ni abonnement. Aucun compte produit n’est nécessaire. Les dons sont facultatifs. Le serveur MCP local est gratuit.

## Que puis-je consulter sans Outlook ?

Lisez les réponses HTML avec tableaux et images intégrées, ouvrez les messages joints dans une fenêtre séparée et consultez contacts, groupes, rendez-vous et réunions. Agrandissez une image et copiez son texte grâce à la reconnaissance optique locale de Windows (OCR), selon les langues installées.

### Comment l’affichage se compare-t-il à celui d’Outlook classique ?

Lors du développement du moteur d’affichage repris par OpenMailStudio, nous avons comparé **6 100 exemples de messages** à leur affichage dans Outlook classique en trois séries. Un modèle de vision local a examiné **9 257 paires de captures** dans les deux ordres. Les longs messages peuvent occuper plusieurs captures et les séries peuvent se recouper. Ces chiffres ne permettent pas de calculer un taux de fidélité.

[Voir quatre comparaisons côte à côte et les résultats des tests antérieurs (en anglais)](../verification.md#classic-outlook-rendering-tests)

## Comment rechercher dans plusieurs fichiers OST et PST ?

Ajoutez vos archives à la **recherche multiboîte**. Recherchez par expéditeur, destinataire ou objet, et incluez le corps des messages si nécessaire. Filtrez par dossier, date, état de lecture ou nom de pièce jointe. Enregistrez les critères. Si le cache est incomplet, vérifiez le nombre de messages non examinés.

## Comment enregistrer des courriels en EML, MSG ou PDF ?

Faites un clic droit sur un ou plusieurs messages. Enregistrez-les séparément ou regroupez-les dans un seul PDF. Les PDF peuvent contenir des pièces jointes lisibles. Vérifiez-les avant tout partage. Un clic droit sur un dossier permet un export EML ou MSG avec ou sans sous-dossiers.

[![Enregistrer sous](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## Puis-je extraire les pièces jointes en lot sans doublons ?

Dans le **centre des pièces jointes**, essayez `*.pdf -draft` pour exclure les PDF dont le nom contient draft. Filtrez par type, expéditeur ou date, ouvrez le message d’origine, classez les fichiers par expéditeur, renommez-les et ignorez les contenus identiques. Exportez la liste en CSV. La recherche porte uniquement sur les noms et les métadonnées des messages. La limite est de 150 Mio par fichier.

[![Centre des pièces jointes](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## Comment convertir gratuitement un OST en PST ?

Choisissez la boîte entière ou sélectionnez des dossiers, dates, expéditeurs et mots-clés. Créez un nouveau PST et consultez le rapport. Pour reprendre, conservez les fichiers de travail, les sources, les réglages et la destination. La conversion ne peut pas recréer les messages absents du cache local.

## Puis-je vérifier, réparer, fractionner et fusionner des PST ?

Effectuez une vérification en lecture seule ou analysez un PST endommagé pour enregistrer les messages vérifiés dans un nouveau PST. La récupération peut être partielle. Fractionnez par date, dossier ou taille, ou fusionnez des archives en ignorant les doublons si souhaité. Examinez le plan avant l’écriture.

## Comment récupérer les courriels d’un fichier OST ou PST endommagé sans Outlook ?

Sur l’écran d’accueil, ouvrez [**Récupération PST / OST**](../usage.md#recover-messages-to-a-new-pst) et sélectionnez une copie du fichier. Tous les modes sont gratuits. L’analyse s’effectue sur votre ordinateur. Vous pouvez enregistrer les résultats dans un nouveau PST sans modifier l’original.

- **Réparation stricte · PST** suit uniquement les références vérifiées de l’index. Essayez ce mode en premier pour un PST endommagé.
- **Récupération approfondie** recherche les blocs de données intacts dans un OST ou un PST dont l’index est endommagé ou absent. Vérifiez les dossiers et les pièces jointes si l’application a reconstitué des liens.

### Peut-on retrouver des courriels supprimés dans un OST ou un PST ?

Le mode **Messages supprimés** recherche les courriels qui ne figurent plus dans les listes des dossiers actuels. Le dossier distinct `Possibly deleted` peut aussi contenir d’anciennes copies. Les données écrasées et les courriels jamais mis en cache dans l’OST sont irrécupérables à partir de ce fichier. Pour les messages incomplets, vous pouvez enregistrer séparément le corps lisible sans pièces jointes ni table des destinataires.

### Quels résultats obtient la récupération approfondie face à OST/PST Studio ?

Nous avons rouvert les fichiers de **31 tests** (25 PST et 6 OST) et comparé les courriels aux originaux. La [version compilée à partir des sources](../verification.md#source-build-retest) a retrouvé plus de courriels conformes aux originaux qu’OST/PST Studio dans **11 cas** et autant dans **20 cas**. La version publiée 1.1.0 figure à part.

| Courriels correspondant aux originaux par cas | OpenMailStudio · Compilation des sources · Récupération approfondie | OpenMailStudio 1.1.0 · Récupération approfondie | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| Tous | 31 | 25 | 20 |
| Une partie | 0 | 6 | 6 |
| Aucun | 0 | 0 | 5 |

Les tests portent sur des témoins et des copies endommagées de quatre fichiers sources. Ils ne permettent pas d’estimer les chances de retrouver un courriel supprimé. [Les 31 résultats et la méthode de test (en anglais)](../verification.md#ost-and-pst-recovery-comparison)

## Un assistant IA peut-il rechercher mes courriels ?

[Configurer un assistant IA et essayer les exemples (en anglais)](../mcp-local.md)

> Avec OpenMailStudio, cherche dans `D:\Mail\sample.pst` les pièces jointes PDF reçues le mois dernier. Donne-moi d’abord uniquement leur nombre.

Autorisez séparément Codex, Claude Desktop ou DeepSeek Harness dans MCP. Lancez des recherches, exportez les résultats, suivez les tâches et révoquez les accès. Les clients autorisés peuvent lire les archives accessibles même fermées et transmettre des données à leur fournisseur. La consultation et la conversion fonctionnent localement sans IA.

## Les services d’IA externes sont-ils payants ?

OpenMailStudio fonctionne sans IA. Si vous connectez un client d’IA, son fournisseur peut facturer un abonnement ou les jetons utilisés. Aucun crédit d’IA n’est inclus.

## Captures d’écran

| Recherche multiboîte | Pièces jointes de plusieurs boîtes |
| --- | --- |
| [![Recherche multiboîte](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![Pièces jointes de plusieurs boîtes](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| Export groupé | Exporter un dossier |
| --- | --- |
| [![Export groupé](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![Exporter un dossier](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| Trouver des PDF et images | Enregistrer sans doublons |
| --- | --- |
| [![Trouver des PDF et images](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![Enregistrer sans doublons](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| Conversion OST vers PST | Réparation PST |
| --- | --- |
| [![Conversion OST vers PST](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![Réparation PST](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| Accueil | Filtres de recherche |
| --- | --- |
| [![Accueil](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![Filtres de recherche](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## Compilation et tests

Installez Visual Studio 2022 ou 2026 avec le développement de bureau en C++, Windows SDK, CMake, Python 3.11+, Node.js 22.12+ et WebView2 Runtime. Extrayez le SDK NuGet Microsoft.Web.WebView2 dans le dossier indiqué et exécutez les commandes PowerShell à la racine du dépôt.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[Guide](../../docs/usage.md) · [Configuration MCP](../../docs/mcp-local.md) · [Outils MCP](../../docs/mcp-server.md) · [Développement](../../DEVELOPMENT.md) · [Moteur](../../engine/README.md)

## Licence

L’application et son moteur intégré sont distribués sous GPL-3.0-only, sans garantie. [GPL-3.0-only](../../LICENSE) · [Mentions tierces](../../THIRD_PARTY_NOTICES.txt)
