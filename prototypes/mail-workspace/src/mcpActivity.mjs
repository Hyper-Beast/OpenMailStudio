// Only the live log view formats private query criteria. Copies and CSV use summaries.
const keys='query sender recipient subject from until includeBody name types minBytes maxBytes mailboxes sourceCount fields body headers attachments format directory output matches unknown failedSources folderOnly subfolders recursive deduplicate groupBy mode yes no normal lost hidden'.split(' ');
const labels={
  zh:'关键词|发件人|收件人|主题包含|开始日期|结束日期|搜索正文|附件名|文件类型|最小字节数|最大字节数|邮箱|邮箱数|读取字段|正文|邮件头|附件列表|格式|输出目录|输出文件|命中|无法确认|失败邮箱|指定文件夹|包含子文件夹|递归查找|按内容去重|分组|拆分方式|是|否|会话正常结束|会话意外中断|会话已结束，查询条件和路径未保留。',
  'zh-Hant':'關鍵字|寄件者|收件者|主旨包含|開始日期|結束日期|搜尋內文|附件名稱|檔案類型|最小位元組數|最大位元組數|信箱|信箱數|讀取欄位|內文|郵件標頭|附件清單|格式|輸出資料夾|輸出檔案|符合|無法確認|失敗信箱|指定資料夾|包含子資料夾|遞迴尋找|按內容去重|分組|分割方式|是|否|工作階段正常結束|工作階段意外中斷|工作階段已結束，未保留查詢條件和路徑。',
  en:'Keyword|From|To|Subject contains|Start date|End date|Search body|Attachment name|File types|Min bytes|Max bytes|Mailbox|Mailboxes|Fields read|Body|Headers|Attachment list|Format|Output folder|Output file|Matches|Uncertain|Failed mailboxes|Selected folder|Subfolders|Recursive|Deduplicate|Group by|Split by|Yes|No|Session closed normally|Session interrupted|Session ended. Search filters and paths were not retained.',
  ja:'キーワード|送信者|宛先|件名に含む|開始日|終了日|本文も検索|添付名|種類|最小バイト数|最大バイト数|メールボックス|メールボックス数|読取項目|本文|ヘッダー|添付一覧|形式|出力フォルダー|出力ファイル|一致|未確認|失敗したメールボックス|指定フォルダー|サブフォルダー|再帰検索|重複排除|分類|分割方法|はい|いいえ|セッション正常終了|セッション中断|セッションは終了しました。検索条件とパスは保存されません。',
  fr:'Mot-clé|Expéditeur|Destinataire|Objet contenant|Début|Fin|Chercher dans le corps|Nom de pièce jointe|Types|Octets min.|Octets max.|Boîte|Nombre de boîtes|Champs lus|Corps|En-têtes|Pièces jointes|Format|Dossier cible|Fichier cible|Résultats|Incertain|Boîtes en échec|Dossier sélectionné|Sous-dossiers|Récursif|Dédupliquer|Regroupement|Découpage|Oui|Non|Session terminée normalement|Session interrompue|Session terminée. Filtres et chemins non conservés.',
  de:'Suchwort|Absender|Empfänger|Betreff enthält|Startdatum|Enddatum|Text durchsuchen|Anhangname|Dateitypen|Min. Bytes|Max. Bytes|Postfach|Postfachanzahl|Gelesene Felder|Text|Kopfzeilen|Anhangliste|Format|Zielordner|Zieldatei|Treffer|Unbestätigt|Fehlgeschlagene Postfächer|Gewählter Ordner|Unterordner|Rekursiv|Duplikate überspringen|Gruppierung|Aufteilung|Ja|Nein|Sitzung regulär beendet|Sitzung unterbrochen|Sitzung beendet. Filter und Pfade wurden nicht gespeichert.',
  es:'Palabra clave|Remitente|Destinatario|El asunto contiene|Inicio|Fin|Buscar en el cuerpo|Nombre del adjunto|Tipos|Bytes mín.|Bytes máx.|Buzón|N.º de buzones|Campos leídos|Cuerpo|Cabeceras|Adjuntos|Formato|Carpeta de salida|Archivo de salida|Coincidencias|Sin confirmar|Buzones con error|Carpeta elegida|Subcarpetas|Recursivo|Omitir duplicados|Agrupar por|Dividir por|Sí|No|Sesión finalizada normalmente|Sesión interrumpida|Sesión finalizada. No se guardaron filtros ni rutas.',
  it:'Parola chiave|Mittente|Destinatario|Oggetto contiene|Inizio|Fine|Cerca nel corpo|Nome allegato|Tipi|Byte min.|Byte max.|Casella|Numero caselle|Campi letti|Corpo|Intestazioni|Allegati|Formato|Cartella di output|File di output|Risultati|Da verificare|Caselle con errori|Cartella scelta|Sottocartelle|Ricorsivo|Ignora duplicati|Raggruppa per|Dividi per|Sì|No|Sessione chiusa normalmente|Sessione interrotta|Sessione conclusa. Filtri e percorsi non conservati.',
  ko:'키워드|보낸 사람|받는 사람|제목 포함|시작일|종료일|본문 검색|첨부 파일명|파일 형식|최소 바이트|최대 바이트|사서함|사서함 수|읽은 필드|본문|헤더|첨부 목록|형식|출력 폴더|출력 파일|일치|미확인|실패한 사서함|선택한 폴더|하위 폴더|재귀 검색|중복 제외|그룹 기준|분할 기준|예|아니요|세션 정상 종료|세션 중단|세션이 종료되었습니다. 검색 조건과 경로는 저장되지 않았습니다.',
  pt:'Palavra-chave|Remetente|Destinatário|Assunto contém|Início|Fim|Pesquisar no corpo|Nome do anexo|Tipos|Bytes mín.|Bytes máx.|Caixa|Número de caixas|Campos lidos|Corpo|Cabeçalhos|Anexos|Formato|Pasta de saída|Arquivo de saída|Resultados|Não confirmado|Caixas com erro|Pasta selecionada|Subpastas|Recursivo|Ignorar duplicados|Agrupar por|Dividir por|Sim|Não|Sessão encerrada normalmente|Sessão interrompida|Sessão encerrada. Filtros e caminhos não foram salvos.'
};

export function activityText(lang='en'){
  const words=(labels[lang]||labels[lang.split('-')[0]]||labels.en).split('|');
  return Object.fromEntries(keys.map((k,i)=>[k,words[i]]));
}

const order='query sender recipient subject name types from until includeBody minBytes maxBytes mailboxes sourceCount folderOnly subfolders recursive fields format groupBy deduplicate mode directory output unknown failedSources'.split(' ');
export function activityFields(detail,labels){
  return order.flatMap(key=>{
    const value=detail[key];
    if(value==null||value===''||(key==='sourceCount'&&value===1&&detail.mailboxes?.length))return [];
    let text=value;
    if(typeof value==='boolean')text=value?labels.yes:labels.no;
    if(Array.isArray(value))text=value.map(v=>key==='fields'&&Object.hasOwn(labels,v)?labels[v]:v).join(', ');
    return [[labels[key],String(text)]];
  });
}
