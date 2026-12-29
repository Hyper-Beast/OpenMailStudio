# OpenMailStudio — Visor de OST y PST y conversor de OST a PST gratuitos

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · **Español** · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio es un visor de correo y conversor de OST a PST **totalmente gratuito y de código abierto** para Windows x64. Abre archivos OST, PST, MSG y EML sin conexión, sin Outlook, sin iniciar sesión en el buzón y sin subir archivos.

[Privacidad](../../store/windows/privacy.md) · [Informar de un problema](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ Apoya OpenMailStudio con una donación voluntaria · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![Vista previa HTML](../../docs/screenshots/02-message.png)

## ¿Puedo abrir un OST o una copia de seguridad PST antigua si se ha eliminado mi cuenta de Exchange?

Sí. Abre directamente una copia local sin Outlook ni la cuenta original. Se admiten archivos OST Unicode (incluida la v36 con páginas de 4 KiB) y PST Unicode (v23 con páginas de 512 bytes). No se pueden leer los PST ANSI antiguos ni los mensajes que solo están en el servidor.

No hay cuotas de exportación por número de mensajes. El límite por archivo adjunto es de 150 MiB. [Pruebas de búsqueda y exportación (en inglés)](../verification.md#what-did-the-tests-show) · [Conversión por línea de comandos con OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## Primeros pasos

Extrae todo el ZIP y ejecuta **OpenMailStudio.exe**. La interfaz requiere Microsoft Edge WebView2 Runtime. Guarda una copia de seguridad y abre una copia del archivo. Las capturas muestran la interfaz en inglés con datos ficticios.

## ¿Son gratuitas todas las funciones?

Sí. Todas las funciones son gratuitas y no tenemos previsto cobrar por ellas en el futuro. No hay periodo de prueba ni funciones de pago. No se requiere suscripción ni cuenta de producto. Las donaciones son voluntarias. El servidor MCP local también es gratuito.

## ¿Qué puedo ver sin Outlook?

Lee respuestas HTML con tablas e imágenes integradas, abre mensajes adjuntos en otra ventana y consulta contactos, grupos, citas y reuniones. Amplía imágenes y copia texto con el OCR local de Windows según los idiomas instalados.

### ¿Cómo se ven los mensajes en comparación con Outlook clásico?

Durante el desarrollo del motor de visualización que heredó OpenMailStudio, comparamos **6.100 muestras de correo** con Outlook clásico en tres rondas. Un modelo de visión local revisó **9.257 pares de capturas** en ambos órdenes. Los mensajes largos pueden ocupar varias capturas y las muestras pueden repetirse entre rondas. Estas cifras no permiten calcular un porcentaje de coincidencia.

[Ver cuatro comparaciones en paralelo y los resultados de las pruebas anteriores (en inglés)](../verification.md#classic-outlook-rendering-tests)

## ¿Cómo busco en varios archivos OST y PST?

Añade los archivos a la **búsqueda en varios buzones**. Busca por remitente, destinatario o asunto e incluye el cuerpo si lo necesitas. Filtra por carpeta, fecha, estado de lectura o nombre del adjunto y guarda los criterios. Si la caché está incompleta, comprueba cuántos mensajes quedaron sin examinar.

## ¿Cómo guardo correos como EML, MSG o PDF?

Haz clic derecho en uno o más mensajes. Guárdalos por separado o combínalos en un PDF. Los PDF pueden incluir adjuntos legibles, así que revísalos antes de compartirlos. Haz clic derecho en una carpeta para exportarla como EML o MSG, con o sin subcarpetas.

[![Guardar correo como](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## ¿Puedo extraer adjuntos en lote sin duplicados?

En el **centro de adjuntos**, prueba `*.pdf -draft` para excluir los PDF con draft en el nombre. Filtra por tipo, remitente o fecha, abre el mensaje original, agrupa por remitente, cambia nombres y omite archivos idénticos. Exporta la lista en CSV. Solo se buscan nombres y metadatos del correo. El límite por adjunto es de 150 MiB.

[![Centro de adjuntos](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## ¿Cómo convierto OST a PST gratis?

Elige todo el buzón o selecciona carpetas, fechas, remitentes y palabras clave. Crea un PST nuevo y revisa el informe. Para reanudar, conserva los archivos de trabajo, los originales, los ajustes y el destino. La conversión no recupera correos ausentes de la caché local.

## ¿Puedo comprobar, reparar, dividir y combinar PST?

Comprueba en modo de solo lectura o analiza un PST dañado y guarda los mensajes verificados en uno nuevo. La recuperación puede ser parcial. Divide por fecha, carpeta o tamaño, o combina archivos con la opción de omitir duplicados. Revisa el plan antes de escribir.

## ¿Cómo recupero correos de un OST o PST dañado sin Outlook?

Abre [**Recuperación PST / OST**](../usage.md#recover-messages-to-a-new-pst) en la pantalla de inicio y selecciona una copia del archivo. Todos los modos son gratuitos. El análisis se realiza en tu equipo y puedes guardar los resultados en un PST nuevo sin modificar el original.

- **Reparación estricta · PST** sigue solo las referencias verificadas del índice. Prueba primero este modo si el PST está dañado.
- **Recuperación profunda** busca bloques de datos intactos en archivos OST y PST cuando el índice está dañado o ausente. Comprueba las carpetas y los adjuntos si la aplicación ha reconstruido las asociaciones.

### ¿Puedo recuperar correos eliminados de un OST o PST?

El modo **Correo eliminado** busca mensajes que ya no aparecen en las listas de las carpetas actuales. La carpeta independiente `Possibly deleted` también puede contener copias antiguas. El archivo no permite recuperar datos sobrescritos ni mensajes que nunca se almacenaron en la caché del OST. Si un mensaje está incompleto, puedes guardar por separado el cuerpo legible sin adjuntos ni tabla de destinatarios.

### ¿Cómo se compara la recuperación profunda con OST/PST Studio?

Volvimos a abrir los archivos de salida de **31 pruebas** (25 PST y 6 OST) y comparamos los mensajes con los originales. La [versión compilada desde el código fuente](../verification.md#source-build-retest) obtuvo más coincidencias que OST/PST Studio en **11 pruebas** y empató en **20**. La versión publicada 1.1.0 figura por separado.

| Mensajes que coincidieron con los originales en cada prueba | OpenMailStudio · Compilación del código fuente · Recuperación profunda | OpenMailStudio 1.1.0 · Recuperación profunda | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| Todos | 31 | 25 | 20 |
| Algunos | 0 | 6 | 6 |
| Ninguno | 0 | 0 | 5 |

Las pruebas incluyen controles y copias dañadas de cuatro archivos de origen. Los resultados no permiten estimar la probabilidad de recuperar correos eliminados. [Los 31 resultados y el método de prueba (en inglés)](../verification.md#ost-and-pst-recovery-comparison)

## ¿Puede un asistente de IA buscar en mi correo?

[Configura tu asistente de IA y prueba los ejemplos (en inglés)](../mcp-local.md)

> Usa OpenMailStudio para buscar en `D:\Mail\sample.pst` los PDF adjuntos que recibí el mes pasado. Por ahora, dime solo cuántos hay.

Autoriza por separado a Codex, Claude Desktop o DeepSeek Harness en MCP. Busca, exporta resultados, revisa tareas y revoca permisos. Los clientes autorizados pueden leer archivos accesibles aunque estén cerrados y enviar datos a sus proveedores. La lectura y conversión normales se ejecutan localmente sin IA.

## ¿Hay que pagar por servicios externos de IA?

OpenMailStudio funciona sin IA. Si conectas un cliente de IA, su proveedor puede cobrar una suscripción o el consumo de tokens. No se incluyen créditos de IA.

## Capturas de pantalla

| Buscar en varios buzones | Buscar adjuntos en varios buzones |
| --- | --- |
| [![Buscar en varios buzones](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![Buscar adjuntos en varios buzones](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| Exportación en lote | Exportar carpeta |
| --- | --- |
| [![Exportación en lote](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![Exportar carpeta](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| Buscar PDF e imágenes | Guardar sin duplicados |
| --- | --- |
| [![Buscar PDF e imágenes](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![Guardar sin duplicados](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST a PST | Reparar PST |
| --- | --- |
| [![OST a PST](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![Reparar PST](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| Inicio | Filtros de búsqueda |
| --- | --- |
| [![Inicio](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![Filtros de búsqueda](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## Compilación y pruebas

Instala Visual Studio 2022 o 2026 con desarrollo de escritorio con C++, Windows SDK, CMake, Python 3.11+, Node.js 22.12+ y WebView2 Runtime. Extrae el SDK NuGet Microsoft.Web.WebView2 en la ruta indicada y ejecuta los comandos en PowerShell desde la raíz del repositorio.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[Guía](../../docs/usage.md) · [Configurar MCP](../../docs/mcp-local.md) · [Herramientas MCP](../../docs/mcp-server.md) · [Desarrollo](../../DEVELOPMENT.md) · [Motor](../../engine/README.md)

## Licencia

La aplicación y su motor integrado se distribuyen bajo GPL-3.0-only, sin garantía. [GPL-3.0-only](../../LICENSE) · [Avisos de terceros](../../THIRD_PARTY_NOTICES.txt)
