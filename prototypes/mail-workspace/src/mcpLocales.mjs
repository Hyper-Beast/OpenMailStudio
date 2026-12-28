// Name the app that receives the tool results in every disclosure.
const connectionText={
  zh:[
    '已配置',
    '允许 {app} 访问本地邮件？',
    '授权后，{app} 可以查找和读取你有权访问的本地邮件，并将邮件和附件保存到你指定的文件夹。',
    'OpenMailStudio 仅在本机处理邮件，不会修改原邮箱，也不会上传邮件或附件。',
    '{app} 可能会将搜索结果、邮件正文等内容发送给其模型服务商。请确认你同意共享这些内容。',
    '配置成功。请完全退出并重新打开 {app}。'
  ],
  'zh-Hant':[
    '已設定','允許 {app} 存取本機郵件？',
    '{app} 可搜尋及讀取你有權存取的本機郵件，並將郵件與附件儲存至指定資料夾。',
    'OpenMailStudio 僅在本機讀取原始信箱，不會修改原件，也不會上傳郵件或附件。',
    '{app} 可能會將搜尋結果、郵件內文等資訊傳送給其模型供應商。請確認你願意與 {app} 共用這些內容。',
    '設定成功。請完全結束並重新開啟 {app}。'
  ],
  en:[
    'Configured','Allow {app} to access local mail?',
    '{app} can search and read local mail you have access to and save messages and attachments to a folder you choose.',
    'OpenMailStudio reads your mailbox locally. It never changes the originals or uploads messages or attachments.',
    '{app} may send search results and message text to its model provider. Continue only if you want to share this content with {app}.',
    'Setup complete. Quit {app} completely, then reopen it.'
  ],
  ja:[
    '設定済み','{app} にローカルメールへのアクセスを許可しますか？',
    '{app} はアクセス権のあるローカルメールを検索、閲覧し、メールと添付ファイルを指定先に保存できます。',
    'OpenMailStudio はこの端末で元のメールボックスを読み取ります。原本の変更やメールと添付ファイルのアップロードは行いません。',
    '{app} は検索結果やメール本文をモデル提供元に送信する場合があります。共有に同意する場合のみ続行してください。',
    '設定が完了しました。{app} を完全に終了してから、もう一度開いてください。'
  ],
  fr:[
    'Configuré','Autoriser {app} à accéder aux messages locaux ?',
    '{app} peut rechercher et lire les messages locaux accessibles et enregistrer les messages et pièces jointes dans le dossier choisi.',
    'OpenMailStudio lit les messages localement, sans modifier les originaux ni envoyer de messages ou de pièces jointes en ligne.',
    '{app} peut transmettre les résultats et le contenu des messages au fournisseur du modèle. Continuez uniquement si vous acceptez ce partage.',
    'Configuration terminée. Quittez complètement {app}, puis relancez cette application.'
  ],
  it:[
    'Configurato','Consentire a {app} di accedere alla posta locale?',
    '{app} può cercare e leggere la posta locale a cui hai accesso e salvare messaggi e allegati nella cartella scelta.',
    'OpenMailStudio legge la posta in locale, senza modificare gli originali né caricare messaggi o allegati online.',
    '{app} può inviare i risultati e il testo dei messaggi al fornitore del modello. Continua solo se accetti questa condivisione.',
    'Configurazione completata. Chiudi completamente {app}, poi riapri l’app.'
  ],
  es:[
    'Configurado','¿Permitir que {app} acceda al correo local?',
    '{app} puede buscar y leer el correo local al que tienes acceso y guardar mensajes y adjuntos en la carpeta elegida.',
    'OpenMailStudio lee el correo en este equipo. No modifica los originales ni sube mensajes o adjuntos a Internet.',
    '{app} puede enviar los resultados y el texto de los mensajes al proveedor del modelo. Continúa solo si aceptas compartir estos datos.',
    'Configuración completada. Cierra {app} por completo y vuelve a abrir la aplicación.'
  ],
  de:[
    'Eingerichtet','Darf {app} auf lokale E-Mails zugreifen?',
    '{app} kann zugängliche lokale E-Mails suchen und lesen sowie Nachrichten und Anhänge im gewählten Ordner speichern.',
    'OpenMailStudio liest das Postfach lokal, verändert keine Originale und lädt weder E-Mails noch Anhänge hoch.',
    '{app} kann Suchergebnisse und Nachrichtentexte an den Modellanbieter senden. Fahren Sie nur fort, wenn Sie damit einverstanden sind.',
    'Einrichtung abgeschlossen. Beenden Sie {app} vollständig und öffnen Sie die App erneut.'
  ],
  ko:[
    '설정됨','{app}의 로컬 메일 접근을 허용할까요?',
    '{app}에서 접근 권한이 있는 로컬 메일을 검색하고 읽거나 메일과 첨부 파일을 지정한 폴더에 저장할 수 있습니다.',
    'OpenMailStudio는 이 기기에서만 메일을 읽습니다. 원본을 변경하거나 메일과 첨부 파일을 업로드하지 않습니다.',
    '{app}에서 검색 결과와 메일 본문을 모델 제공업체에 전송할 수 있습니다. 공유에 동의하는 경우에만 계속하세요.',
    '설정이 완료되었습니다. {app} 앱을 완전히 종료한 후 다시 열어 주세요.'
  ],
  pt:[
    'Configurado','Permitir que {app} acesse o email local?',
    '{app} pode pesquisar e ler emails locais aos quais você tem acesso e salvar mensagens e anexos na pasta escolhida.',
    'O OpenMailStudio lê emails localmente, sem alterar os originais nem enviar mensagens ou anexos para a Internet.',
    '{app} pode enviar os resultados e o texto das mensagens ao provedor do modelo. Continue apenas se concordar em compartilhar esses dados.',
    'Configuração concluída. Feche totalmente o aplicativo {app} e abra-o novamente.'
  ]
};
const buildSwitch={
  zh:['已配置其他版本','切换到此版本','切换后将撤销另一版本的授权，未完成的任务可能中断。请先完成任务，再切换并重启客户端。'],
  'zh-Hant':['已設定其他版本','切換至此版本','切換後將撤銷另一版本的授權，未完成的工作可能中斷。請先完成工作，再切換並重新啟動用戶端。'],
  en:['Another version is configured','Switch to this version','Switching revokes access for the other version and may interrupt running tasks. Finish them first, then switch and restart the client.'],
  ja:['別のバージョンを設定済み','このバージョンに切り替え','切り替えると別のバージョンのアクセス権が取り消され、実行中の処理が中断する場合があります。処理を終えてから切り替え、クライアントを再起動してください。'],
  fr:['Autre version configurée','Utiliser cette version','Le changement révoque l’accès de l’autre version et peut interrompre les tâches en cours. Terminez-les avant de changer de version, puis redémarrez le client.'],
  it:['Altra versione configurata','Usa questa versione','Il cambio revoca l’accesso all’altra versione e può interrompere le attività in corso. Completale prima di cambiare versione, poi riavvia il client.'],
  es:['Otra versión configurada','Usar esta versión','El cambio revoca el acceso de la otra versión y puede interrumpir tareas en curso. Termínalas antes de cambiar y luego reinicia el cliente.'],
  de:['Andere Version eingerichtet','Zu dieser Version wechseln','Beim Wechsel verliert die andere Version den Zugriff. Laufende Aufgaben können abbrechen. Schließen Sie diese zuerst ab, wechseln Sie dann und starten Sie den Client neu.'],
  ko:['다른 버전이 설정됨','이 버전으로 전환','전환하면 다른 버전의 접근 권한이 취소되고 진행 중인 작업이 중단될 수 있습니다. 작업을 마친 후 전환하고 클라이언트를 다시 시작하세요.'],
  pt:['Outra versão configurada','Usar esta versão','A troca revoga o acesso da outra versão e pode interromper tarefas em andamento. Conclua as tarefas antes de trocar e depois reinicie o cliente.']
};
export function connection(lang,client){
  const language=lang.split('-')[0];
  const app={codex:language==='zh'?'ChatGPT（Codex）':'ChatGPT (Codex)',claude:'Claude Desktop',deepseek:'DeepSeek Harness'}[client];
  const lines=connectionText[lang]||connectionText[language]||connectionText.en;
  const [configured,title,access,local,sharing,next]=lines.map(s=>s.replaceAll('{app}',app));
  const [otherBuild,switchBuild,switchWarning]=buildSwitch[lang]||buildSwitch[language]||buildSwitch.en;
  return {app,configured,title,access,local,sharing,next,otherBuild,switchBuild,switchWarning};
}

const guides={
  zh:['使用指南','暂无操作记录','连接 AI 应用','点击「一键配置」，阅读并确认授权后，完全退出并重新打开所选应用。','手动配置','在操作日志中查看任务进度、展开详情或取消正在运行的任务。','已复制','返回操作日志'],
  'zh-Hant':['使用指南','尚無操作記錄','連接 AI 應用程式','按「一鍵設定」，閱讀並確認授權後，完全結束並重新開啟所選應用程式。','手動設定','在操作記錄中查看進度、展開詳細資料或取消進行中的工作。','已複製','返回操作記錄'],
  en:['User guide','No activity yet','Connect an AI app','Select Set up and review the access notice. After confirming, quit the app completely and reopen it.','Manual setup','In Activity, check progress, expand an entry for details or cancel a running task.','Copied','Back to activity'],
  ja:['使い方','操作履歴はありません','AI アプリに接続','「設定する」を選び、アクセス内容を確認して許可します。選択したアプリを完全に終了し、開き直します。','手動設定','操作履歴で進捗や詳細を確認したり、実行中の処理をキャンセルしたりできます。','コピー済み','操作履歴に戻る'],
  fr:['Guide d’utilisation','Aucune activité','Connecter une application IA','Cliquez sur Configurer et vérifiez les autorisations. Après confirmation, quittez complètement l’application et relancez-la.','Configuration manuelle','Dans le journal, suivez la progression, affichez les détails ou annulez une tâche en cours.','Copié','Retour au journal'],
  it:['Guida all’uso','Nessuna attività','Collega un’app di IA','Seleziona Configura e leggi le autorizzazioni. Dopo la conferma chiudi completamente l’app scelta e riaprila.','Configurazione manuale','Nel registro puoi vedere i progressi e i dettagli o annullare un’attività in corso.','Copiato','Torna al registro'],
  es:['Guía de uso','Sin actividad','Conecta una aplicación de IA','Selecciona Configurar y revisa los permisos. Tras confirmar, cierra por completo la aplicación elegida y vuelve a abrirla.','Configuración manual','En Actividad puedes consultar el progreso y los detalles o cancelar una tarea en curso.','Copiado','Volver a la actividad'],
  de:['Anleitung','Noch keine Aktivitäten','KI-App verbinden','Wählen Sie „Einrichten“ und prüfen Sie die Zugriffsrechte. Schließen Sie nach der Bestätigung die App vollständig und öffnen Sie sie erneut.','Manuelle Einrichtung','Im Protokoll können Sie Fortschritt und Details prüfen oder laufende Aufgaben abbrechen.','Kopiert','Zurück zum Protokoll'],
  ko:['사용 가이드','아직 작업 기록이 없습니다','AI 앱 연결','설정을 누르고 접근 권한을 확인하세요. 승인한 후 선택한 앱을 완전히 종료하고 다시 여세요.','수동 설정','작업 기록에서 진행 상황과 세부 정보를 확인하거나 진행 중인 작업을 취소할 수 있습니다.','복사됨','작업 기록으로 돌아가기'],
  pt:['Guia de uso','Nenhuma atividade','Conecte um aplicativo de IA','Selecione Configurar e confira as permissões. Após confirmar, feche totalmente o aplicativo escolhido e abra-o novamente.','Configuração manual','Em Atividade, consulte o progresso e os detalhes ou cancele uma tarefa em andamento.','Copiado','Voltar à atividade']
};
const afterSetup={
  zh:'以后可以直接在 AI 客户端里查邮件，无需打开 OpenMailStudio 主窗口。',
  'zh-Hant':'之後可以直接在 AI 用戶端查詢郵件，無需開啟 OpenMailStudio 主視窗。',
  en:'You can then search your mail directly in your AI app without opening the OpenMailStudio window.',
  ja:'以降は OpenMailStudio のメイン画面を開かずに、AI アプリから直接メールを検索できます。',
  fr:'Vous pourrez ensuite rechercher vos e-mails directement dans votre application IA sans ouvrir la fenêtre de OpenMailStudio.',
  it:'Potrai quindi cercare le email direttamente nell’app di IA senza aprire la finestra di OpenMailStudio.',
  es:'Después podrás buscar correos directamente en tu aplicación de IA sin abrir la ventana de OpenMailStudio.',
  de:'Danach können Sie direkt in Ihrer KI-App nach E-Mails suchen, ohne das Fenster von OpenMailStudio zu öffnen.',
  ko:'이후에는 OpenMailStudio 기본 창을 열지 않고도 AI 앱에서 바로 메일을 검색할 수 있습니다.',
  pt:'Depois, você poderá pesquisar emails diretamente no aplicativo de IA sem abrir a janela do OpenMailStudio.'
};
const guideTip={
  zh:['查邮件无需打开 OpenMailStudio 主窗口','ChatGPT（Codex）、Claude Desktop 和 DeepSeek Harness 都支持。配置好任意一款，就能直接在对话里查邮件。'],
  'zh-Hant':['查詢郵件無需開啟 OpenMailStudio 主視窗','ChatGPT（Codex）、Claude Desktop 和 DeepSeek Harness 都支援。設定好任一款，就能直接在對話中查詢郵件。'],
  en:['You can keep the OpenMailStudio window closed','Set up any of the three apps to search your mail directly in chat. This works with ChatGPT (Codex), Claude Desktop and DeepSeek Harness.'],
  ja:['設定後は OpenMailStudio のメイン画面を開く必要はありません','ChatGPT（Codex）、Claude Desktop、DeepSeek Harness のどれを設定しても、チャットで直接メールを検索できます。'],
  fr:['La fenêtre de OpenMailStudio peut rester fermée','Configurez ChatGPT (Codex), Claude Desktop ou DeepSeek Harness pour rechercher vos e-mails directement dans la conversation. Les trois applications le permettent.'],
  it:['Puoi lasciare chiusa la finestra di OpenMailStudio','Configura una delle tre app per cercare le email direttamente nella chat. Funziona con ChatGPT (Codex), Claude Desktop e DeepSeek Harness.'],
  es:['Puedes dejar cerrada la ventana de OpenMailStudio','Configura ChatGPT (Codex), Claude Desktop o DeepSeek Harness para buscar correos directamente en el chat. Las tres aplicaciones lo permiten.'],
  de:['Das Fenster von OpenMailStudio kann geschlossen bleiben','Mit ChatGPT (Codex), Claude Desktop und DeepSeek Harness können Sie nach der Einrichtung direkt im Chat nach E-Mails suchen.'],
  ko:['설정 후에는 OpenMailStudio 기본 창을 열지 않아도 됩니다','ChatGPT(Codex), Claude Desktop, DeepSeek Harness 중 어느 앱을 설정해도 채팅에서 바로 메일을 검색할 수 있습니다.'],
  pt:['Você pode manter a janela do OpenMailStudio fechada','Configure qualquer um dos três aplicativos para pesquisar emails diretamente na conversa. Funciona com ChatGPT (Codex), Claude Desktop e DeepSeek Harness.']
};
export function guideText(lang='en'){
  const [title,empty,choose,setup,manual,check,copied,back]=guides[lang]||guides[lang.split('-')[0]]||guides.en;
  const direct=afterSetup[lang]||afterSetup[lang.split('-')[0]]||afterSetup.en;
  const [tipTitle,tipText]=guideTip[lang]||guideTip[lang.split('-')[0]]||guideTip.en;
  return {title,empty,choose,setup,manual,check,copied,back,direct,tipTitle,tipText};
}

// Setup, activity, and operation strings in the same order as McpWindow.
export const locales={
  "zh-Hant": [
    "MCP 服務|讓 AI 助理在本機尋找、讀取和匯出郵件。|用戶端設定|未偵測到|尚未設定|待確認|請檢查同名項目|設定檔格式錯誤|請檢查寫入權限|無法啟動|用戶端原則限制|一鍵設定|移除設定|重新偵測|取消|繼續設定|未連線|已連線|操作記錄|複製|在連接器新增本機 stdio 服務 openmailstudio。貼上命令，再複製參數逐行貼上。確認後測試。|已撤銷授權。請在 DeepSeek Harness 的連接器中移除 openmailstudio。|重試|撤銷|未完成工作會在安全點停止。|複製命令|執行中|排隊",
    "清空|匯出記錄|開啟資料夾|工作階段已結束|成功|失敗|部分完成|已取消|正在取消|意外中斷|已儲存|重複|連線|中斷連線|上一頁|下一頁|工作階段|複製參數",
    "尋找信箱|信箱資訊|列出資料夾|搜尋郵件|讀取郵件|搜尋附件|匯出郵件|擷取附件|附件查重|匯出清單|轉換信箱|分割 PST|合併 PST|檢查 PST|修復 PST"
  ],
  "ja": [
    "MCP サービス|AI アシスタントでローカルメールを検索、閲覧、保存します。|クライアント設定|未検出|未設定|確認待ち|同名の設定を確認してください|設定ファイルが無効です|書き込み権限を確認してください|起動できません|ポリシーによる制限|設定する|設定を削除|再検出|キャンセル|続行|未接続|接続済み|操作履歴|コピー|コネクタでローカル stdio の openmailstudio を追加します。コマンドと引数を別々に貼り付け、確認してテストします。|アクセス許可を取り消しました。DeepSeek Harness のコネクタから openmailstudio を削除してください。|再試行|解除|処理中の作業は安全に停止します。|コマンドをコピー|実行中|待機中",
    "消去|CSV 出力|フォルダーを開く|セッション終了|成功|失敗|一部完了|取消済み|取消中|中断|保存済み|重複|接続|切断|前へ|次へ|セッション|引数をコピー",
    "メールボックス検索|メールボックス情報|フォルダー一覧|メール検索|メール閲覧|添付検索|メール出力|添付保存|重複確認|一覧出力|変換|PST 分割|PST 結合|PST 検査|PST 修復"
  ],
  "fr": [
    "Service MCP|Recherchez, lisez et exportez vos messages locaux avec votre assistant IA.|Clients|Non détecté|Non configuré|En attente|Vérifiez le nom du serveur|Configuration invalide|Vérifiez les droits d’écriture|Lanceur indisponible|Bloqué par une règle|Configurer|Retirer|Actualiser|Annuler|Continuer|Hors ligne|Connecté|Journal|Copier|Dans Connecteurs, ajoutez openmailstudio en stdio local. Collez la commande et les arguments séparément. Confirmez et testez la connexion.|Accès révoqué. Supprimez openmailstudio des connecteurs de DeepSeek Harness.|Réessayer|Révoquer|Les tâches en cours seront arrêtées dès que possible.|Copier la commande|En cours|En attente",
    "Effacer|Exporter en CSV|Ouvrir le dossier|Session terminée|Réussi|Échec|Partiel|Annulé|Annulation|Interrompu|Enregistrés|Doublons|Connexion|Déconnexion|Précédent|Suivant|Sessions|Copier les arguments",
    "Recherche de boîtes|Informations|Dossiers|Recherche de messages|Lecture|Recherche de pièces jointes|Export de messages|Extraction|Doublons|Inventaire|Conversion|Fractionnement PST|Fusion PST|Contrôle PST|Réparation PST"
  ],
  "it": [
    "Servizio MCP|Cerca, leggi ed esporta la posta locale con il tuo assistente IA.|Client|Non rilevato|Non configurato|Da confermare|Verifica il nome del server|Configurazione non valida|Controlla i permessi di scrittura|Avvio non disponibile|Bloccato dai criteri|Configura|Rimuovi|Rileva|Annulla|Continua|Non connesso|Connesso|Registro|Copia|Nei connettori aggiungi openmailstudio come stdio locale. Incolla comando e argomenti separatamente. Conferma e prova.|Accesso revocato. Rimuovi openmailstudio dai connettori di DeepSeek Harness.|Riprova|Revoca|Le attività si fermeranno al prossimo punto sicuro.|Copia comando|In corso|In coda",
    "Cancella|Esporta CSV|Apri cartella|Sessione terminata|Completato|Errore|Parziale|Annullato|Annullamento|Interrotto|Salvati|Duplicati|Connessione|Disconnessione|Indietro|Avanti|Sessioni|Copia argomenti",
    "Trova caselle|Informazioni|Cartelle|Cerca messaggi|Lettura|Cerca allegati|Esporta posta|Salva allegati|Duplicati|Esporta elenco|Conversione|Divisione PST|Unione PST|Verifica PST|Riparazione PST"
  ],
  "es": [
    "Servicio MCP|Busca, lee y exporta correo local con tu asistente de IA.|Clientes|No detectado|Sin configurar|Pendiente|Revisa el nombre del servidor|Configuración no válida|Comprueba los permisos|Inicio no disponible|Bloqueado por directiva|Configurar|Quitar|Detectar|Cancelar|Continuar|Sin conexión|Conectado|Actividad|Copiar|En Conectores, añade openmailstudio como stdio local. Pega el comando y los argumentos por separado. Confirma y prueba.|Acceso revocado. Elimina openmailstudio de los conectores de DeepSeek Harness.|Reintentar|Revocar|Las tareas se detendrán en el siguiente punto seguro.|Copiar comando|En curso|En cola",
    "Borrar|Exportar CSV|Abrir carpeta|Sesión finalizada|Correcto|Error|Parcial|Cancelado|Cancelando|Interrumpido|Guardados|Duplicados|Conexión|Desconexión|Anterior|Siguiente|Sesiones|Copiar argumentos",
    "Buscar buzones|Información|Carpetas|Buscar mensajes|Leer mensaje|Buscar adjuntos|Exportar mensajes|Guardar adjuntos|Duplicados|Exportar lista|Conversión|División PST|Combinación PST|Verificación PST|Reparación PST"
  ],
  "de": [
    "MCP-Dienst|Lokale E-Mails mit dem KI-Assistenten suchen, lesen und exportieren.|Clients|Nicht erkannt|Nicht eingerichtet|Bestätigung ausstehend|Servernamen prüfen|Ungültige Konfiguration|Schreibrechte prüfen|Start nicht möglich|Durch Richtlinie gesperrt|Einrichten|Entfernen|Erneut suchen|Abbrechen|Weiter|Getrennt|Verbunden|Protokoll|Kopieren|In Konnektoren openmailstudio als lokalen stdio-Server hinzufügen. Befehl und Argumente getrennt einfügen, bestätigen und testen.|Zugriff widerrufen. Entfernen Sie openmailstudio aus den Konnektoren in DeepSeek Harness.|Erneut versuchen|Widerrufen|Aufträge werden am nächsten sicheren Punkt beendet.|Befehl kopieren|Aktiv|Wartend",
    "Leeren|CSV exportieren|Ordner öffnen|Sitzung beendet|Erfolgreich|Fehler|Teilweise|Abgebrochen|Abbruch läuft|Unterbrochen|Gespeichert|Duplikate|Verbinden|Trennen|Zurück|Weiter|Sitzungen|Argumente kopieren",
    "Postfachsuche|Postfachinfo|Ordner|Nachrichtensuche|Lesen|Anhangsuche|E-Mail-Export|Anhänge speichern|Duplikate|Liste exportieren|Konvertierung|PST teilen|PST verbinden|PST prüfen|PST reparieren"
  ],
  "ko": [
    "MCP 서비스|AI 도우미로 로컬 메일을 검색하고 읽고 내보냅니다.|클라이언트|감지되지 않음|미설정|확인 대기|같은 이름의 설정 확인|잘못된 구성|쓰기 권한 확인|시작할 수 없음|정책에 의해 차단됨|설정|설정 제거|다시 검색|취소|계속|연결 안 됨|연결됨|작업 기록|복사|커넥터에서 openmailstudio 로컬 stdio 서버를 추가하세요. 명령과 인수를 따로 붙여넣고 확인한 후 테스트하세요.|접근 권한이 해제되었습니다. DeepSeek Harness의 커넥터에서 openmailstudio를 제거하세요.|재시도|해제|진행 중인 작업은 안전한 시점에 중지됩니다.|명령 복사|실행 중|대기 중",
    "지우기|CSV 내보내기|폴더 열기|세션 종료|성공|실패|일부 완료|취소됨|취소 중|중단됨|저장됨|중복|연결|연결 해제|이전|다음|세션|인수 복사",
    "사서함 검색|사서함 정보|폴더 목록|메일 검색|메일 읽기|첨부 검색|메일 내보내기|첨부 저장|중복 검사|목록 내보내기|변환|PST 분할|PST 병합|PST 검사|PST 복구"
  ],
  "pt": [
    "Serviço MCP|Busque, leia e exporte emails locais com seu assistente de IA.|Clientes|Não detectado|Não configurado|Aguardando confirmação|Confira o nome do servidor|Configuração inválida|Verifique as permissões|Inicialização indisponível|Bloqueado por política|Configurar|Remover|Detectar|Cancelar|Continuar|Desconectado|Conectado|Atividade|Copiar|Em Conectores, adicione openmailstudio como stdio local. Cole o comando e os argumentos separadamente. Confirme e teste.|Acesso revogado. Remova openmailstudio dos conectores do DeepSeek Harness.|Tentar novamente|Revogar|As tarefas serão interrompidas no próximo ponto seguro.|Copiar comando|Em execução|Na fila",
    "Limpar|Exportar CSV|Abrir pasta|Sessão encerrada|Sucesso|Falha|Parcial|Cancelado|Cancelando|Interrompido|Salvos|Duplicados|Conexão|Desconexão|Anterior|Próxima|Sessões|Copiar argumentos",
    "Buscar caixas|Informações|Pastas|Buscar emails|Ler mensagem|Buscar anexos|Exportar emails|Salvar anexos|Duplicados|Exportar lista|Conversão|Dividir PST|Mesclar PST|Verificar PST|Reparar PST"
  ]
};
