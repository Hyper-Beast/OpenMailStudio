# OpenMailStudio — Visualizzatore OST e PST e convertitore da OST a PST gratuiti

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · **Italiano** · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio è un visualizzatore di email e convertitore da OST a PST **completamente gratuito e open source** per Windows x64. Apri file OST, PST, MSG ed EML offline, senza Outlook, senza accedere alla casella e senza caricare file online.

[Privacy](../../store/windows/privacy.md) · [Segnala un problema](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ Sostieni OpenMailStudio con una donazione facoltativa · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![Anteprima HTML](../../docs/screenshots/02-message.png)

## Posso aprire un file OST o un vecchio backup PST dopo la rimozione del mio account Exchange?

Sì. Apri direttamente una copia locale senza Outlook né l’account originale. Sono supportati i file OST Unicode (inclusa la v36 con pagine da 4 KiB) e PST Unicode (v23 con pagine da 512 byte). Non puoi leggere i vecchi PST ANSI o i messaggi rimasti solo sul server.

Non ci sono quote sul numero di messaggi esportati. Il limite per ogni allegato è di 150 MiB. [Test di ricerca ed esportazione (in inglese)](../verification.md#what-did-the-tests-show) · [Conversione da riga di comando con OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## Primi passi

Estrai tutto lo ZIP e avvia **OpenMailStudio.exe**. L’interfaccia richiede Microsoft Edge WebView2 Runtime. Conserva un backup e apri una copia dell’archivio. Le schermate mostrano l’interfaccia inglese con dati fittizi.

## Tutte le funzioni sono gratuite?

Sì. Tutte le funzioni sono gratuite e non prevediamo di renderle a pagamento. Non ci sono periodi di prova, sblocchi a pagamento, abbonamenti o account obbligatori. Le donazioni sono facoltative. Anche il server MCP locale è gratuito.

## Cosa posso vedere senza Outlook?

Leggi risposte HTML con tabelle e immagini incorporate, apri le email allegate in una finestra separata e consulta contatti, gruppi, appuntamenti e riunioni. Ingrandisci le immagini e copia il testo con l’OCR locale di Windows in base alle lingue installate.

### Come si presenta un messaggio rispetto a Outlook classico?

Durante lo sviluppo del motore di visualizzazione ereditato da OpenMailStudio, abbiamo confrontato **6.100 campioni di posta** con Outlook classico in tre sessioni. Un modello di visione locale ha esaminato **9.257 coppie di schermate** in entrambi gli ordini. I messaggi lunghi possono occupare più schermate e i campioni possono ripetersi tra le sessioni. Da questi numeri non si può ricavare una percentuale di corrispondenza.

[Quattro confronti affiancati e risultati dei test precedenti (in inglese)](../verification.md#classic-outlook-rendering-tests)

## Come cerco in più file OST e PST?

Aggiungi gli archivi alla **ricerca in più caselle**. Cerca per mittente, destinatario e oggetto o includi il corpo dei messaggi. Filtra per cartella, data, stato di lettura o nome dell’allegato. Salva i criteri per riutilizzarli. Se la cache è incompleta, verifica il numero di messaggi non esaminati.

## Come salvo le email in EML, MSG o PDF?

Fai clic con il pulsante destro su uno o più messaggi. Salvali separatamente o uniscili in un PDF. I PDF possono incorporare gli allegati leggibili, quindi controllali prima di condividerli. Dal menu della cartella puoi esportare in EML o MSG includendo, se vuoi, le sottocartelle.

[![Salva email come](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## Posso estrarre più allegati evitando i duplicati?

Nel **centro allegati**, prova `*.pdf -draft` per escludere i PDF con draft nel nome. Filtra per tipo, mittente o data, apri l’email originale, raggruppa per mittente, rinomina i file e salta contenuti identici. Esporta l’elenco in CSV. La ricerca considera solo nomi e metadati dei messaggi. Il limite è di 150 MiB per allegato.

[![Centro allegati](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## Come converto gratis da OST a PST?

Scegli tutta la casella o seleziona cartelle, date, mittenti e parole chiave. Crea un nuovo PST e verifica il rapporto. Per riprendere, conserva i file di lavoro e lascia invariati origini, impostazioni e destinazione. La conversione non ricrea i messaggi mancanti nella cache locale.

## Posso verificare, riparare, dividere e unire i PST?

Esegui un controllo in sola lettura o analizza un PST danneggiato e salva i messaggi verificati in uno nuovo. Il recupero può essere parziale. Dividi per data, cartella o dimensione oppure unisci gli archivi con la possibilità di saltare i duplicati. Controlla il piano prima di scrivere.

## Come posso recuperare le email da un file OST o PST danneggiato senza Outlook?

Nella schermata iniziale apri [**Recupero PST / OST**](../usage.md#recover-messages-to-a-new-pst) e seleziona una copia del file. Tutte le modalità sono gratuite. La scansione avviene sul computer e puoi salvare i risultati in un nuovo PST senza modificare l’originale.

- **Riparazione rigorosa · PST** segue solo i riferimenti verificati dell’indice. Prova prima questa modalità se il PST è danneggiato.
- **Recupero approfondito** cerca blocchi di dati integri nei file OST e PST con indice danneggiato o mancante. Se l’app ha ricostruito i collegamenti, controlla le cartelle e gli allegati.

### Posso recuperare email eliminate da un OST o un PST?

La modalità **Posta eliminata** cerca i messaggi assenti dagli elenchi delle cartelle attuali. La cartella separata `Possibly deleted` può contenere anche vecchie copie. Dal file non si possono recuperare dati sovrascritti o email mai salvate nella cache OST. Per i messaggi incompleti puoi salvare separatamente il corpo leggibile senza allegati né tabella dei destinatari.

### Come si confronta il recupero approfondito con OST/PST Studio?

Abbiamo riaperto i file prodotti in **31 prove** (25 PST e 6 OST) e confrontato i messaggi con gli originali. La [versione compilata dai sorgenti](../verification.md#source-build-retest) ha ottenuto più corrispondenze di OST/PST Studio in **11 prove** e lo stesso numero in **20**. La versione pubblicata 1.1.0 è indicata separatamente.

| Messaggi corrispondenti agli originali per prova | OpenMailStudio · Build dai sorgenti · Recupero approfondito | OpenMailStudio 1.1.0 · Recupero approfondito | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| Tutti | 31 | 25 | 20 |
| Alcuni | 0 | 6 | 6 |
| Nessuno | 0 | 0 | 5 |

Le prove includono campioni di controllo e copie danneggiate di quattro file di origine. Questi risultati non permettono di stimare la probabilità di recuperare le email eliminate. [Tutti i 31 risultati e il metodo di prova (in inglese)](../verification.md#ost-and-pst-recovery-comparison)

## Un assistente IA può cercare nelle mie email?

[Configura l’assistente IA e prova gli esempi (in inglese)](../mcp-local.md)

> Usa OpenMailStudio per cercare in `D:\Mail\sample.pst` gli allegati PDF ricevuti il mese scorso. Per ora dimmi solo quanti sono.

Autorizza singolarmente Codex, Claude Desktop o DeepSeek Harness in MCP. Cerca negli archivi, esporta risultati, verifica le attività e revoca l’accesso. I client autorizzati possono leggere archivi accessibili anche se chiusi e inviare dati ai fornitori. Lettura e conversione normali avvengono in locale senza IA.

## I servizi di IA esterni sono a pagamento?

OpenMailStudio funziona senza IA. Se colleghi un client di IA, il fornitore può addebitare un abbonamento o il consumo di token. Non sono inclusi crediti per l’IA.

## Schermate

| Cerca in più caselle | Cerca allegati in più caselle |
| --- | --- |
| [![Cerca in più caselle](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![Cerca allegati in più caselle](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| Esportazione in blocco | Esporta cartella |
| --- | --- |
| [![Esportazione in blocco](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![Esporta cartella](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| Trova PDF e immagini | Salva senza duplicati |
| --- | --- |
| [![Trova PDF e immagini](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![Salva senza duplicati](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| Da OST a PST | Riparazione PST |
| --- | --- |
| [![Da OST a PST](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![Riparazione PST](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| Pagina iniziale | Filtri di ricerca |
| --- | --- |
| [![Pagina iniziale](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![Filtri di ricerca](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## Compilazione e test

Installa Visual Studio 2022 o 2026 con sviluppo desktop in C++, Windows SDK, CMake, Python 3.11+, Node.js 22.12+ e WebView2 Runtime. Estrai l’SDK NuGet Microsoft.Web.WebView2 nella cartella indicata ed esegui i comandi in PowerShell dalla radice del repository.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[Guida](../../docs/usage.md) · [Configurazione MCP](../../docs/mcp-local.md) · [Strumenti MCP](../../docs/mcp-server.md) · [Sviluppo](../../DEVELOPMENT.md) · [Motore](../../engine/README.md)

## Licenza

L’applicazione e il motore integrato sono distribuiti con licenza GPL-3.0-only, senza garanzia. [GPL-3.0-only](../../LICENSE) · [Avvisi di terze parti](../../THIRD_PARTY_NOTICES.txt)
