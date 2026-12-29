# OpenMailStudio — Kostenloser OST- und PST-Viewer mit OST-zu-PST-Konverter

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · **Deutsch** · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio ist ein **vollständig kostenloser, quelloffener** E-Mail-Viewer und OST-zu-PST-Konverter für Windows x64. Öffnen Sie OST-, PST-, MSG- und EML-Dateien offline, ohne Outlook, Anmeldung beim Postfach oder Upload.

[Datenschutz](../../store/windows/privacy.md) · [Problem melden](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ OpenMailStudio mit einer freiwilligen Spende unterstützen · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![HTML-Vorschau](../../docs/screenshots/02-message.png)

## Kann ich nach dem Löschen meines Exchange-Kontos noch eine OST-Datei oder eine alte PST-Sicherung öffnen?

Ja. Öffnen Sie eine lokale Kopie direkt, ohne Outlook oder das ursprüngliche Konto. Unterstützt werden Unicode-OST-Dateien (einschließlich v36 mit 4-KiB-Seiten) und Unicode-PST-Dateien (v23 mit 512-Byte-Seiten). Alte ANSI-PSTs und Nachrichten, die nur auf dem Server liegen, lassen sich nicht lesen.

Für den Export gibt es kein Nachrichtenkontingent. Pro Anhang gilt eine Grenze von 150 MiB. [Testergebnisse für Suche und Export (Englisch)](../verification.md#what-did-the-tests-show) · [Konvertierung per Befehlszeile mit OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## Erste Schritte

Entpacken Sie das gesamte ZIP-Archiv und starten Sie **OpenMailStudio.exe**. Die Oberfläche benötigt die Microsoft Edge WebView2 Runtime. Legen Sie eine Sicherung an und arbeiten Sie mit einer Kopie des Archivs. Alle Bildschirmfotos zeigen die englische Oberfläche mit fiktiven Daten.

## Sind wirklich alle Funktionen kostenlos?

Ja. Alle Funktionen sind vollständig kostenlos. Wir planen auch künftig keine Gebühren. Es gibt keine Testfrist, kostenpflichtigen Freischaltungen oder Abos. Sie brauchen kein Produktkonto. Spenden sind freiwillig. Auch der lokale MCP-Server ist kostenlos.

## Was kann ich ohne Outlook ansehen?

Lesen Sie HTML-Antworten mit Tabellen und eingebetteten Bildern. Öffnen Sie angehängte Nachrichten in einem eigenen Fenster und sehen Sie Kontakte, Gruppen, Termine und Besprechungen ein. Vergrößern Sie Bilder und kopieren Sie Text per lokaler Windows-OCR. Die verfügbaren Sprachen hängen von den installierten Sprachpaketen ab.

### Wie sieht die Darstellung im Vergleich zum klassischen Outlook aus?

Bei der Entwicklung der von OpenMailStudio übernommenen Anzeige haben wir in drei Durchgängen **6.100 Nachrichtenbeispiele** mit dem klassischen Outlook verglichen. Ein lokales Bildanalysemodell prüfte **9.257 Bildschirmfoto-Paare** jeweils in beiden Reihenfolgen. Lange Nachrichten wurden teils aufgeteilt, einzelne Nachrichten konnten mehrfach vorkommen. Daraus lässt sich keine Übereinstimmungsquote ableiten.

[Vier direkte Bildvergleiche und frühere Testergebnisse (Englisch)](../verification.md#classic-outlook-rendering-tests)

## Wie durchsuche ich mehrere OST- und PST-Dateien?

Fügen Sie der **postfachübergreifenden Suche** Archive hinzu. Suchen Sie nach Absender, Empfänger und Betreff oder beziehen Sie den Nachrichtentext ein. Filtern Sie nach Ordner, Datum, Lesestatus oder Anlagennamen und speichern Sie die Kriterien. Prüfen Sie bei lückenhaftem Cache die Anzahl ungeprüfter Nachrichten.

## Wie speichere ich E-Mails als EML, MSG oder PDF?

Klicken Sie mit der rechten Maustaste auf eine oder mehrere Nachrichten. Speichern Sie sie einzeln oder in einer gemeinsamen PDF-Datei. Prüfen Sie PDFs vor der Weitergabe auf eingebettete Anlagen. Über das Kontextmenü eines Ordners exportieren Sie EML oder MSG, auf Wunsch mit Unterordnern.

[![E-Mail speichern unter](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## Kann ich Anlagen gesammelt extrahieren und Duplikate überspringen?

Mit `*.pdf -draft` im **Anlagencenter** schließen Sie PDFs mit draft im Namen aus. Filtern Sie nach Typ, Absender oder Datum, öffnen Sie die Originalnachricht, gruppieren Sie Dateien nach Absender, benennen Sie sie um und überspringen Sie identische Inhalte. Die Liste lässt sich als CSV exportieren. Die Suche erfasst nur Dateinamen und E-Mail-Metadaten. Pro Anlage gilt ein Limit von 150 MiB.

[![Anlagencenter](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## Wie konvertiere ich OST kostenlos in PST?

Wählen Sie das ganze Postfach oder bestimmte Ordner, Zeiträume, Absender und Stichwörter. Schreiben Sie eine neue PST und prüfen Sie den Bericht. Zum Fortsetzen müssen Arbeitsdateien, Eingaben, Einstellungen und Ziel unverändert bleiben. Im Cache fehlende Nachrichten lassen sich durch die Konvertierung nicht wiederherstellen.

## Kann ich PST-Dateien prüfen, reparieren, teilen und zusammenführen?

Prüfen Sie eine PST schreibgeschützt oder scannen Sie eine beschädigte Datei und speichern Sie verifizierte Nachrichten in einer neuen PST. Eine Wiederherstellung kann unvollständig sein. Teilen Sie Archive nach Datum, Ordner oder Größe oder führen Sie sie optional ohne Duplikate zusammen. Prüfen Sie vor dem Schreiben die Vorschau.

## Wie kann ich E-Mails aus einer beschädigten OST- oder PST-Datei ohne Outlook wiederherstellen?

Öffnen Sie auf der Startseite [**PST / OST-Wiederherstellung**](../usage.md#recover-messages-to-a-new-pst) und wählen Sie eine Kopie der Datei aus. Alle Modi sind kostenlos. Die Prüfung läuft lokal. Speichern Sie das Ergebnis in einer neuen PST-Datei. Die Quelldatei bleibt unverändert.

- **Strikte Reparatur · PST** folgt nur geprüften Indexverweisen. Versuchen Sie diesen Modus zuerst bei einer beschädigten PST-Datei.
- **Tiefensuche** sucht in OST- und PST-Dateien nach intakten Datenblöcken, wenn der Index beschädigt ist oder fehlt. Prüfen Sie Ordner und Anhänge, wenn die App Verknüpfungen rekonstruiert hat.

### Kann ich gelöschte E-Mails aus einer OST- oder PST-Datei wiederherstellen?

**Gelöschte E-Mails** sucht nach Nachrichten, die in den aktuellen Ordnerlisten fehlen. Der separate Ordner `Possibly deleted` kann auch ältere Kopien enthalten. Überschriebene Daten und nie lokal in der OST-Datei gespeicherte Nachrichten lassen sich daraus nicht wiederherstellen. Bei unvollständigen Nachrichten können Sie den lesbaren Text ohne Anhänge und Empfängertabellen separat speichern.

### Wie schneidet die Tiefensuche im Vergleich zu OST/PST Studio ab?

Wir haben die Ausgabedateien in **31 Testfällen** (25 PST, 6 OST) erneut geöffnet und mit den Originalnachrichten verglichen. Die [aus dem Quellcode erstellte Version](../verification.md#source-build-retest) lieferte in **11 Fällen** mehr Übereinstimmungen als OST/PST Studio und in **20 Fällen** gleich viele. Die veröffentlichte Version 1.1.0 ist separat aufgeführt.

| Übereinstimmung pro Testfall | OpenMailStudio · Quellcode-Build · Tiefensuche | OpenMailStudio 1.1.0 · Tiefensuche | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| Alle Nachrichten | 31 | 25 | 20 |
| Ein Teil der Nachrichten | 0 | 6 | 6 |
| Keine Nachricht | 0 | 0 | 5 |

Die Testfälle umfassen Kontrollen und beschädigte Kopien von vier Ausgangsdateien. Daraus lässt sich keine Erfolgsquote für die Wiederherstellung gelöschter E-Mails ableiten. [Alle 31 Ergebnisse und die Testmethode (Englisch)](../verification.md#ost-and-pst-recovery-comparison)

## Kann ein KI-Assistent meine E-Mails durchsuchen?

[KI einrichten und Beispielanfragen ausprobieren (Englisch)](../mcp-local.md)

> Suche mit OpenMailStudio in `D:\Mail\sample.pst` nach PDF-Anhängen, die ich letzten Monat erhalten habe. Nenne mir zunächst nur die Anzahl.

Autorisieren Sie Codex, Claude Desktop oder DeepSeek Harness einzeln über MCP. Sie können suchen, Ergebnisse exportieren, Aufträge prüfen und Zugriffe widerrufen. Autorisierte Clients können auch geschlossene, zugängliche Archive lesen und Daten an ihre Anbieter übermitteln. Lesen und Konvertieren funktionieren lokal ohne KI.

## Kostet ein externer KI-Dienst extra?

OpenMailStudio funktioniert ohne KI. Wenn Sie einen KI-Client verbinden, kann dessen Anbieter ein Abo oder die verbrauchten Tokens berechnen. KI-Guthaben ist nicht enthalten.

## Bildschirmfotos

| Mehrere Postfächer durchsuchen | Postfachübergreifende Anlagensuche |
| --- | --- |
| [![Mehrere Postfächer durchsuchen](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![Postfachübergreifende Anlagensuche](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| Sammelexport | Ordner exportieren |
| --- | --- |
| [![Sammelexport](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![Ordner exportieren](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| PDFs und Bilder finden | Anlagen ohne Duplikate speichern |
| --- | --- |
| [![PDFs und Bilder finden](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![Anlagen ohne Duplikate speichern](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST in PST konvertieren | PST reparieren |
| --- | --- |
| [![OST in PST konvertieren](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![PST reparieren](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| Startseite | Suchfilter |
| --- | --- |
| [![Startseite](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![Suchfilter](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## Kompilieren und testen

Installieren Sie Visual Studio 2022 oder 2026 mit Desktopentwicklung für C++, Windows SDK, CMake, Python ab 3.11, Node.js ab 22 und WebView2 Runtime. Entpacken Sie das NuGet-SDK Microsoft.Web.WebView2 im angegebenen Verzeichnis und führen Sie die Befehle in PowerShell im Stammverzeichnis des Repositorys aus.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[Handbuch](../../docs/usage.md) · [MCP einrichten](../../docs/mcp-local.md) · [MCP-Werkzeuge](../../docs/mcp-server.md) · [Entwicklung](../../DEVELOPMENT.md) · [Konverter](../../engine/README.md)

## Lizenz

Anwendung und integrierter Konverter werden unter GPL-3.0-only ohne Gewährleistung bereitgestellt. [GPL-3.0-only](../../LICENSE) · [Hinweise zu Drittanbietern](../../THIRD_PARTY_NOTICES.txt)
