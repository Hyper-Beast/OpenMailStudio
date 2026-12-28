const fields=['support','free','choose','browser','thanks','pst','ost','general','invite','never','later'];
const copy={
 'zh-Hans':[
  '支持开发者','赞助完全自愿，所有功能永久免费。','选择赞助方式','点击后将在浏览器中打开对应的赞助页面。','感谢使用 OpenMailStudio',
  '如果 PST 修复功能帮你找回了重要邮件，','如果 OST 转 PST 功能为你节省了时间，','如果它帮你找到了重要邮件，或是节省了时间，','欢迎请开发者喝杯咖啡，支持后续开发。','不再提醒','稍后再说'],
 'zh-Hant':[
  '支持開發者','贊助完全自願，所有功能永久免費。','選擇贊助方式','點選後會在瀏覽器中開啟對應的贊助頁面。','感謝使用 OpenMailStudio',
  '如果 PST 修復功能幫你找回了重要郵件，','如果 OST 轉 PST 功能為你節省了時間，','如果它幫你找到了重要郵件，或是節省了時間，','歡迎請開發者喝杯咖啡，支持後續開發。','不再提醒','稍後再說'],
 en:[
  'Support the developer','Donations are optional. All features will always be free.','Choose how to contribute','The selected donation page will open in your browser.','Thanks for using OpenMailStudio',
  'Did PST repair help you recover important messages?','Did converting OST to PST save you time?','Did OpenMailStudio help you find a message or save time?','Buy the developer a coffee to support future updates.','Don’t ask again','Maybe later'],
 ja:[
  '開発者を応援','寄付は任意です。すべての機能を今後も無料でお使いいただけます。','応援方法を選択','選択した寄付ページがブラウザーで開きます。','OpenMailStudio のご利用ありがとうございます',
  'PST の修復で大切なメールを取り戻せましたか？','OST から PST への変換で時間を節約できましたか？','大切なメールを探す際に役立ちましたか？','コーヒー一杯分の寄付で、今後の開発を応援できます。','今後は表示しない','後で'],
 fr:[
  'Soutenir le développeur','Les dons sont facultatifs. Toutes les fonctions resteront gratuites.','Choisir un moyen de soutien','La page de don choisie s’ouvrira dans votre navigateur.','Merci d’utiliser OpenMailStudio',
  'La réparation du fichier PST vous a aidé à retrouver des messages importants ?','La conversion OST vers PST vous a fait gagner du temps ?','OpenMailStudio vous a aidé à retrouver vos messages ou à gagner du temps ?','Offrez un café au développeur pour soutenir les prochaines mises à jour.','Ne plus me le demander','Plus tard'],
 it:[
  'Sostieni lo sviluppatore','Le donazioni sono facoltative. Tutte le funzioni resteranno gratuite.','Scegli come contribuire','La pagina per la donazione si aprirà nel browser.','Grazie per aver scelto OpenMailStudio',
  'La riparazione del file PST ti ha aiutato a recuperare messaggi importanti?','La conversione da OST a PST ti ha fatto risparmiare tempo?','OpenMailStudio ti ha aiutato a trovare messaggi o a risparmiare tempo?','Offri un caffè allo sviluppatore per sostenere i prossimi aggiornamenti.','Non chiedermelo più','Più tardi'],
 es:[
  'Apoyar al desarrollador','Las donaciones son voluntarias. Todas las funciones seguirán siendo gratuitas.','Elige cómo colaborar','La página de donación elegida se abrirá en el navegador.','Gracias por usar OpenMailStudio',
  '¿La reparación del archivo PST te ha ayudado a recuperar correos importantes?','¿La conversión de OST a PST te ha ahorrado tiempo?','¿OpenMailStudio te ha ayudado a encontrar correos o a ahorrar tiempo?','Invita al desarrollador a un café para apoyar las próximas actualizaciones.','No volver a preguntar','Más tarde'],
 de:[
  'Entwickler unterstützen','Spenden sind freiwillig. Alle Funktionen bleiben kostenlos.','Unterstützung auswählen','Die gewählte Spendenseite öffnet sich im Browser.','Danke, dass Sie OpenMailStudio nutzen',
  'Konnten Sie durch die PST-Reparatur wichtige E-Mails wiederherstellen?','Hat Ihnen die Umwandlung von OST in PST Zeit gespart?','Hat Ihnen OpenMailStudio bei der Suche nach E-Mails geholfen oder Zeit gespart?','Mit einem Kaffee für den Entwickler unterstützen Sie die Weiterentwicklung.','Nicht mehr fragen','Später'],
 ko:[
  '개발자 후원하기','후원은 선택 사항입니다. 모든 기능은 앞으로도 무료입니다.','후원 방법 선택','선택한 후원 페이지가 브라우저에서 열립니다.','OpenMailStudio를 이용해 주셔서 감사합니다',
  'PST 복구로 중요한 메일을 되찾으셨나요?','OST를 PST로 변환해 시간을 절약하셨나요?','메일을 찾거나 시간을 절약하는 데 도움이 되었나요?','개발자에게 커피 한 잔을 선물하고 앞으로의 개발을 응원해 주세요.','다시 묻지 않기','나중에'],
 'pt-BR':[
  'Apoiar o desenvolvedor','As doações são opcionais. Todos os recursos continuarão gratuitos.','Escolha como contribuir','A página de doação escolhida será aberta no navegador.','Obrigado por usar o OpenMailStudio',
  'O reparo do arquivo PST ajudou você a recuperar e-mails importantes?','A conversão de OST para PST fez você economizar tempo?','O OpenMailStudio ajudou você a encontrar e-mails ou a economizar tempo?','Pague um café ao desenvolvedor para apoiar as próximas atualizações.','Não perguntar novamente','Mais tarde']
};
const workspace={
 'zh-Hans':['离线邮件工作区','按需启用本地 MCP 服务，让 AI 客户端查询和导出邮件。'],
 'zh-Hant':['離線郵件工作區','可啟用本機 MCP 服務，讓 AI 用戶端查詢和匯出郵件。'],
 en:['Offline email workspace','Enable the optional local MCP service to let AI clients search and export mail.'],
 ja:['オフラインメールワークスペース','ローカル MCP サービスを有効にすると、AI クライアントからメールを検索、エクスポートできます。'],
 fr:['Messagerie hors ligne','Le service MCP local facultatif permet aux clients IA de rechercher et d’exporter des messages.'],
 it:['Area di lavoro per la posta offline','Attiva il servizio MCP locale per consentire ai client IA di cercare ed esportare messaggi.'],
 es:['Espacio de trabajo de correo sin conexión','Activa el servicio MCP local para que los clientes de IA puedan buscar y exportar correos.'],
 de:['Offline-Arbeitsbereich für E-Mails','Mit dem optionalen lokalen MCP-Dienst können KI-Clients E-Mails suchen und exportieren.'],
 ko:['오프라인 메일 작업 공간','로컬 MCP 서비스를 켜면 AI 클라이언트에서 메일을 검색하고 내보낼 수 있습니다.'],
 'pt-BR':['Espaço de trabalho de e-mail offline','Ative o serviço MCP local para que clientes de IA possam pesquisar e exportar e-mails.']
};
const features={
 'zh-Hans':['离线打开 OST、PST、EML 和 MSG 文件，查看邮件、联系人和日历。','跨邮箱搜索邮件和附件，按条件筛选、查重并批量导出。','将 OST 转为 PST，或检查、修复、拆分和合并 PST 文件。'],
 'zh-Hant':['離線開啟 OST、PST、EML 和 MSG 檔案，檢視郵件、聯絡人和行事曆。','跨信箱搜尋郵件和附件，依條件篩選、找出重複項目並批次匯出。','將 OST 轉為 PST，或檢查、修復、分割和合併 PST 檔案。'],
 en:['Open OST, PST, EML and MSG files offline to view messages, contacts and calendars.','Search across mailboxes, filter messages and attachments, find duplicates and export in bulk.','Convert OST to PST, or check, repair, split and merge PST files.'],
 ja:['OST、PST、EML、MSG ファイルをオフラインで開き、メール、連絡先、予定表を確認できます。','複数のメールボックスからメールや添付ファイルを検索し、絞り込み、重複の確認、一括エクスポートができます。','OST から PST への変換と、PST の検査、修復、分割、結合に対応しています。'],
 fr:['Ouvrez des fichiers OST, PST, EML et MSG hors ligne pour consulter vos messages, contacts et calendriers.','Recherchez des messages et des pièces jointes dans plusieurs boîtes, filtrez les résultats, repérez les doublons et exportez par lots.','Convertissez les fichiers OST en PST ou vérifiez, réparez, scindez et fusionnez des fichiers PST.'],
 it:['Apri i file OST, PST, EML e MSG offline per consultare messaggi, contatti e calendari.','Cerca messaggi e allegati in più caselle, filtra i risultati, trova i duplicati ed esporta in blocco.','Converti i file OST in PST oppure verifica, ripara, dividi e unisci i file PST.'],
 es:['Abre archivos OST, PST, EML y MSG sin conexión para consultar correos, contactos y calendarios.','Busca correos y adjuntos en varios buzones, filtra los resultados, identifica duplicados y exporta por lotes.','Convierte archivos OST a PST o comprueba, repara, divide y combina archivos PST.'],
 de:['Öffnen Sie OST-, PST-, EML- und MSG-Dateien offline und sehen Sie E-Mails, Kontakte und Kalender ein.','Suchen Sie in mehreren Postfächern nach E-Mails und Anhängen, filtern Sie Treffer, finden Sie Duplikate und exportieren Sie mehrere Elemente auf einmal.','Wandeln Sie OST in PST um oder prüfen, reparieren, teilen und kombinieren Sie PST-Dateien.'],
 ko:['OST, PST, EML, MSG 파일을 오프라인으로 열어 메일, 연락처와 일정을 확인하세요.','여러 사서함에서 메일과 첨부 파일을 검색하고 결과를 필터링하거나 중복을 찾아 일괄 내보낼 수 있습니다.','OST를 PST로 변환하거나 PST 파일을 검사, 복구, 분할, 병합할 수 있습니다.'],
 'pt-BR':['Abra arquivos OST, PST, EML e MSG offline para consultar e-mails, contatos e calendários.','Pesquise e-mails e anexos em várias caixas, filtre resultados, encontre duplicatas e exporte em lote.','Converta OST em PST ou verifique, repare, divida e mescle arquivos PST.']
};
export function messages(code){
 if(copy[code]?.length!==fields.length)throw new Error(code);
 return {subtitle:workspace[code][0],features:[...features[code],workspace[code][1]],...Object.fromEntries(fields.map((key,i)=>[key,copy[code][i]]))};
}
