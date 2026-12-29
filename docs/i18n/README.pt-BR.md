# OpenMailStudio — Visualizador de OST e PST e conversor de OST para PST gratuitos

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · **Português (Brasil)**

O OpenMailStudio é um visualizador de emails e conversor de OST para PST **totalmente gratuito e de código aberto** para Windows x64. Abra arquivos OST, PST, MSG e EML offline, sem Outlook, sem entrar na conta de email e sem enviar arquivos.

[Privacidade](../../store/windows/privacy.md) · [Relatar problema](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ Apoie o OpenMailStudio com uma doação voluntária · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![Visualização de email HTML](../../docs/screenshots/02-message.png)

## Posso abrir um OST ou um backup PST antigo depois que minha conta do Exchange foi excluída?

Sim. Abra uma cópia local sem precisar do Outlook ou da conta original. Há suporte para OST Unicode (incluindo a v36 com páginas de 4 KiB) e PST Unicode (v23 com páginas de 512 bytes). Não é possível ler arquivos PST ANSI antigos nem mensagens que estejam apenas no servidor.

Não há cota de mensagens para exportação. O limite por anexo é de 150 MiB. [Testes de pesquisa e exportação (em inglês)](../verification.md#what-did-the-tests-show) · [Conversão pela linha de comando com OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## Primeiros passos

Extraia todo o ZIP e execute **OpenMailStudio.exe**. A interface requer o Microsoft Edge WebView2 Runtime. Mantenha um backup e abra uma cópia do arquivo. Todas as capturas mostram a interface em inglês com dados fictícios.

## Todos os recursos são gratuitos?

Sim. Todos os recursos são gratuitos e não temos planos de cobrar por eles no futuro. Não há prazo de avaliação nem recursos pagos. Não é necessário ter assinatura ou conta do produto. As doações são opcionais. O servidor MCP local também é gratuito.

## O que posso visualizar sem o Outlook?

Leia respostas em HTML com tabelas e imagens incorporadas, abra mensagens anexadas em outra janela e consulte contatos, grupos, compromissos e reuniões. Amplie imagens e copie texto com o OCR local do Windows, conforme os idiomas instalados.

### Como a exibição das mensagens se compara à do Outlook clássico?

Durante o desenvolvimento do mecanismo de exibição adotado pelo OpenMailStudio, comparamos **6.100 amostras de mensagens** com o Outlook clássico em três rodadas. Um modelo de visão local analisou **9.257 pares de capturas de tela** nas duas ordens. Mensagens longas podem ocupar várias capturas e as amostras podem se repetir entre rodadas. Esses números não permitem calcular uma taxa de correspondência.

[Veja quatro comparações lado a lado e os resultados dos testes anteriores (em inglês)](../verification.md#classic-outlook-rendering-tests)

## Como pesquisar em vários arquivos OST e PST?

Adicione arquivos à **pesquisa em várias caixas de correio**. Pesquise por remetente, destinatário e assunto ou inclua o corpo das mensagens. Filtre por pasta, data, status de leitura ou nome do anexo. Salve os critérios para reutilizá-los. Se o cache estiver incompleto, confira quantas mensagens ficaram sem verificação.

## Como salvar emails em EML, MSG ou PDF?

Clique com o botão direito em uma ou mais mensagens. Salve cada uma separadamente ou combine a seleção em um PDF. Os PDFs podem incorporar anexos legíveis. Confira antes de compartilhar. Clique com o botão direito em uma pasta para exportar em EML ou MSG e escolha se deseja incluir subpastas.

[![Salvar email como](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## Posso extrair anexos em lote e ignorar duplicatas?

Na **Central de anexos**, use `*.pdf -draft` para excluir PDFs com draft no nome. Filtre por tipo, remetente ou data, abra o email original, agrupe por remetente, renomeie arquivos e ignore conteúdos idênticos. Exporte a lista em CSV. A pesquisa considera apenas nomes de arquivos e metadados dos emails. O limite é de 150 MiB por anexo.

[![Central de anexos](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## Como converter OST para PST gratuitamente?

Escolha a caixa inteira ou selecione pastas, datas, remetentes e palavras-chave. Crie um PST e confira o relatório. Para retomar, preserve os arquivos de trabalho, as origens, as configurações e o destino. A conversão não recria emails ausentes do cache local.

## Posso verificar, reparar, dividir e mesclar arquivos PST?

Execute uma verificação somente leitura ou examine um PST danificado e salve as mensagens verificadas em um novo PST. A recuperação pode ser parcial. Divida por data, pasta ou tamanho ou mescle arquivos com a opção de ignorar duplicatas. Confira o plano antes de gravar.

## Como recuperar emails de um arquivo OST ou PST danificado sem o Outlook?

Na tela inicial, abra [**Recuperação PST / OST**](../usage.md#recover-messages-to-a-new-pst) e selecione uma cópia do arquivo. Todos os modos são gratuitos. A verificação é local e você pode salvar os resultados em um novo PST sem alterar o original.

- **Reparo estrito · PST** segue apenas as referências verificadas do índice. Experimente esse modo primeiro se o PST estiver danificado.
- **Recuperação profunda** procura blocos de dados intactos em arquivos OST e PST quando o índice está danificado ou ausente. Se o aplicativo reconstruiu os vínculos, confira as pastas e os anexos.

### Posso recuperar emails excluídos de um OST ou PST?

O modo **Mensagens excluídas** procura emails que já não aparecem nas listas das pastas atuais. A pasta separada `Possibly deleted` também pode conter cópias antigas. Não é possível recuperar do arquivo dados sobrescritos nem emails que nunca foram armazenados no cache do OST. Para mensagens incompletas, você pode salvar separadamente o corpo legível sem anexos nem tabela de destinatários.

### Como a recuperação profunda se compara ao OST/PST Studio?

Reabrimos os arquivos de saída de **31 testes** (25 PST e 6 OST) e comparamos as mensagens com as originais. A [versão compilada do código-fonte](../verification.md#source-build-retest) obteve mais correspondências que o OST/PST Studio em **11 testes** e empatou em **20**. A versão publicada 1.1.0 aparece em uma coluna separada.

| Mensagens que corresponderam às originais por teste | OpenMailStudio · Compilação do código-fonte · Recuperação profunda | OpenMailStudio 1.1.0 · Recuperação profunda | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| Todas | 31 | 25 | 20 |
| Algumas | 0 | 6 | 6 |
| Nenhuma | 0 | 0 | 5 |

Os testes incluem amostras de controle e cópias danificadas de quatro arquivos de origem. Esses resultados não permitem estimar a probabilidade de recuperar emails excluídos. [Todos os 31 resultados e o método de teste (em inglês)](../verification.md#ost-and-pst-recovery-comparison)

## Um assistente de IA pode pesquisar meus emails?

[Configure seu assistente de IA e teste os exemplos (em inglês)](../mcp-local.md)

> Use o OpenMailStudio para encontrar em `D:\Mail\sample.pst` os anexos em PDF que recebi no mês passado. Por enquanto, diga apenas quantos são.

Autorize individualmente o Codex, o Claude Desktop ou o DeepSeek Harness no MCP. Pesquise, exporte resultados, acompanhe tarefas e revogue o acesso. Clientes autorizados podem ler arquivos acessíveis mesmo fechados e enviar dados aos provedores. A leitura e a conversão comuns funcionam localmente sem IA.

## É preciso pagar por serviços externos de IA?

O OpenMailStudio funciona sem IA. Se você conectar um cliente de IA, o provedor poderá cobrar uma assinatura ou pelo uso de tokens. Não há créditos de IA incluídos.

## Capturas de tela

| Pesquisar em várias caixas | Buscar anexos em várias caixas |
| --- | --- |
| [![Pesquisar em várias caixas](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![Buscar anexos em várias caixas](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| Exportação em lote | Exportar pasta |
| --- | --- |
| [![Exportação em lote](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![Exportar pasta](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| Localizar PDFs e imagens | Salvar anexos sem duplicatas |
| --- | --- |
| [![Localizar PDFs e imagens](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![Salvar anexos sem duplicatas](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST para PST | Reparar PST |
| --- | --- |
| [![OST para PST](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![Reparar PST](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| Início | Filtros de pesquisa |
| --- | --- |
| [![Início](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![Filtros de pesquisa](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## Compilação e testes

Instale o Visual Studio 2022 ou 2026 com desenvolvimento para desktop em C++, Windows SDK, CMake, Python 3.11+, Node.js 22.12+ e WebView2 Runtime. Extraia o SDK NuGet Microsoft.Web.WebView2 no diretório indicado e execute no PowerShell a partir da raiz do repositório.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[Guia](../../docs/usage.md) · [Configuração do MCP](../../docs/mcp-local.md) · [Ferramentas MCP](../../docs/mcp-server.md) · [Desenvolvimento](../../DEVELOPMENT.md) · [Mecanismo](../../engine/README.md)

## Licença

O aplicativo e o mecanismo integrado são distribuídos sob a GPL-3.0-only, sem garantia. [GPL-3.0-only](../../LICENSE) · [Avisos de terceiros](../../THIRD_PARTY_NOTICES.txt)
