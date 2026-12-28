const apps='ChatGPT（Codex）、Claude Desktop、DeepSeek Harness';
const clients='ChatGPT (Codex), Claude Desktop, DeepSeek Harness';
const notices={
  zh:[
    '使用 MCP 前，请先了解','我已知晓，下次不再显示','继续进入',
    '未能保存此选择。请重试，或取消勾选后继续。',
    ['原邮箱只读','OpenMailStudio 在本机处理邮件，不会修改或删除原始 OST、PST 文件，也不会将任何文件上传到服务器。'],
    ['第三方 AI 如何处理数据',apps+' 等应用可能会将邮件内容、附件等数据发送至 AI 服务商的服务器。数据的使用和保存方式取决于相应的服务协议和隐私政策。'],
    ['文件操作风险','如果你还授予 AI 应用文件写入权限，它可能通过其他工具误改或删除原文件。请先备份重要文件，并在确认操作前核对文件路径和操作内容。'],
    ['用量与费用','使用 AI 服务会消耗 Token（词元），并可能产生费用。OpenMailStudio 不提供 Token 或 AI 服务额度。具体费用以 AI 服务商的计费规则为准。']
  ],
  'zh-Hant':[
    '使用 MCP 前，請先瞭解','我已瞭解，下次不再顯示','繼續進入',
    '無法儲存此選項。請重試，或取消勾選後繼續。',
    ['原始信箱僅供讀取','OpenMailStudio 在本機處理郵件，不會修改或刪除原始 OST、PST 檔案，也不會將任何檔案上傳至伺服器。'],
    ['第三方 AI 如何處理資料',apps+' 等應用程式可能會將郵件內容、附件等資料傳送至 AI 服務商的伺服器。資料的使用和保存方式取決於各服務商的服務條款和隱私權政策。'],
    ['檔案操作風險','如果你另行授予 AI 應用程式寫入檔案的權限，它可能透過其他工具誤改或刪除原始檔案。請先備份重要檔案，並在確認操作前核對路徑及操作內容。'],
    ['用量與費用','使用 AI 服務會消耗 Token（詞元），並可能產生費用。OpenMailStudio 不提供 Token 或 AI 服務額度。費用依 AI 服務商的計費規則而定。']
  ],
  en:[
    'Before you use MCP','I understand. Don’t show this again.','Continue',
    'Couldn’t save your choice. Try again or clear the checkbox to continue.',
    ['Original mailboxes are read-only','OpenMailStudio processes mail on your computer. It does not change or delete your original OST or PST files or upload any files to a server.'],
    ['How AI apps handle data','Apps such as ChatGPT (Codex), Claude Desktop and DeepSeek Harness may send email content, attachments and other data to their AI providers’ servers. Each provider’s terms and privacy policy govern how it uses and retains your data.'],
    ['File access risks','If you separately give an AI app write access, it could accidentally change or delete original files through other tools. Back up important files and check the paths and requested actions before approving them.'],
    ['Usage and fees','AI services consume tokens and may incur charges. OpenMailStudio does not supply tokens or AI credits. Your AI provider’s pricing applies.']
  ],
  ja:[
    'MCP を使う前に','内容を理解しました。次回から表示しない','続ける',
    '設定を保存できません。再試行するか、チェックを外して続けてください。',
    ['元のメールボックスは読み取り専用です','OpenMailStudio はこの PC 上でメールを処理します。元の OST・PST ファイルを変更、削除したり、ファイルをサーバーにアップロードしたりすることはありません。'],
    ['外部 AI によるデータの取り扱い',apps+' などのアプリは、メール本文や添付ファイルなどを AI 提供元のサーバーに送信する場合があります。利用と保存には各社の利用規約とプライバシーポリシーが適用されます。'],
    ['ファイル操作のリスク','AI アプリに別途書き込み権限を与えると、他のツールを通じて元のファイルを誤って変更・削除する可能性があります。重要なファイルをバックアップし、承認前にパスと操作内容を確認してください。'],
    ['使用量と料金','AI の利用にはトークン（Token）を消費し、料金が発生する場合があります。OpenMailStudio はトークンや AI 利用枠を提供しません。各 AI 提供元の料金体系が適用されます。']
  ],
  ko:[
    'MCP 사용 전 알아두세요','확인했습니다. 다시 표시하지 않기','계속',
    '설정을 저장하지 못했습니다. 다시 시도하거나 선택을 해제하고 계속하세요.',
    ['원본 사서함은 읽기 전용입니다','OpenMailStudio는 이 컴퓨터에서 메일을 처리하며 원본 OST 및 PST 파일을 변경하거나 삭제하지 않습니다. 어떤 파일도 서버에 업로드하지 않습니다.'],
    ['외부 AI의 데이터 처리',clients+' 등의 앱은 메일 본문과 첨부 파일 등을 AI 제공업체의 서버로 전송할 수 있습니다. 데이터 사용 및 보관에는 해당 업체의 이용약관과 개인정보 처리방침이 적용됩니다.'],
    ['파일 작업 시 주의 사항','AI 앱에 별도로 쓰기 권한을 부여하면 다른 도구를 통해 원본 파일이 실수로 변경되거나 삭제될 수 있습니다. 중요한 파일을 백업하고 승인 전에 경로와 작업 내용을 확인하세요.'],
    ['사용량과 요금','AI 서비스는 토큰(Token)을 사용하며 요금이 발생할 수 있습니다. OpenMailStudio는 토큰이나 AI 크레딧을 제공하지 않습니다. AI 제공업체의 요금 정책이 적용됩니다.']
  ],
  fr:[
    'Avant d’utiliser MCP','J’ai compris. Ne plus afficher.','Continuer',
    'Impossible d’enregistrer ce choix. Réessayez ou décochez la case pour continuer.',
    ['Boîtes en lecture seule','OpenMailStudio traite les messages sur cet ordinateur. Il ne modifie ni ne supprime les fichiers OST et PST d’origine et ne transfère aucun fichier vers un serveur.'],
    ['Traitement des données par les applications d’IA','ChatGPT (Codex), Claude Desktop et DeepSeek Harness peuvent envoyer vos messages, pièces jointes et autres données aux serveurs de leurs fournisseurs d’IA. Leurs conditions et politiques de confidentialité régissent l’utilisation et la conservation de ces données.'],
    ['Risques pour vos fichiers','Si vous donnez séparément un accès en écriture à une application d’IA, elle peut, via d’autres outils, modifier ou supprimer vos originaux par erreur. Sauvegardez les fichiers importants et vérifiez les chemins et les actions avant de les autoriser.'],
    ['Consommation et frais','Les services d’IA consomment des jetons (tokens) et peuvent être payants. OpenMailStudio ne fournit ni jetons ni crédits d’IA. Les tarifs de votre fournisseur s’appliquent.']
  ],
  de:[
    'Vor der Nutzung von MCP','Verstanden. Nicht erneut anzeigen.','Weiter',
    'Die Auswahl konnte nicht gespeichert werden. Versuchen Sie es erneut oder entfernen Sie das Häkchen.',
    ['Originaldateien bleiben unverändert','OpenMailStudio verarbeitet E-Mails lokal, ändert oder löscht keine ursprünglichen OST- oder PST-Dateien und lädt keine Dateien auf Server hoch.'],
    ['Datenverarbeitung durch KI-Apps','ChatGPT (Codex), Claude Desktop und DeepSeek Harness können E-Mails, Anhänge und weitere Daten an die Server ihrer KI-Anbieter senden. Nutzung und Speicherung richten sich nach den jeweiligen Nutzungsbedingungen und Datenschutzrichtlinien.'],
    ['Risiken beim Dateizugriff','Erteilen Sie einer KI-App zusätzlich Schreibrechte, kann sie über andere Werkzeuge versehentlich Originale ändern oder löschen. Sichern Sie wichtige Dateien und prüfen Sie vor der Freigabe Pfade und Aktionen.'],
    ['Nutzung und Kosten','KI-Dienste verbrauchen Tokens und können Kosten verursachen. OpenMailStudio stellt weder Tokens noch KI-Guthaben bereit. Es gelten die Tarife Ihres KI-Anbieters.']
  ],
  es:[
    'Antes de usar MCP','Entendido. No volver a mostrar.','Continuar',
    'No se pudo guardar tu elección. Vuelve a intentarlo o desmarca la casilla para continuar.',
    ['Buzones originales de solo lectura','OpenMailStudio procesa el correo en este equipo. No modifica ni elimina los archivos OST o PST originales ni sube archivos a ningún servidor.'],
    ['Uso de los datos por la IA','ChatGPT (Codex), Claude Desktop y DeepSeek Harness pueden enviar mensajes, adjuntos y otros datos a los servidores de sus proveedores de IA. El uso y la conservación de los datos se rigen por sus condiciones y políticas de privacidad.'],
    ['Riesgos para los archivos','Si concedes por separado permisos de escritura a una aplicación de IA, podría modificar o eliminar los originales por error mediante otras herramientas. Haz copias de seguridad y revisa las rutas y las acciones antes de autorizarlas.'],
    ['Consumo y costes','Los servicios de IA consumen tokens y pueden generar cargos. OpenMailStudio no incluye tokens ni créditos de IA. Se aplican las tarifas de tu proveedor.']
  ],
  it:[
    'Prima di usare MCP','Ho capito. Non mostrare più.','Continua',
    'Impossibile salvare la scelta. Riprova o deseleziona la casella per continuare.',
    ['Caselle originali in sola lettura','OpenMailStudio elabora la posta su questo computer. Non modifica né elimina i file OST o PST originali e non carica alcun file sui server.'],
    ['Trattamento dei dati da parte delle app di IA','ChatGPT (Codex), Claude Desktop e DeepSeek Harness possono inviare messaggi, allegati e altri dati ai server dei rispettivi fornitori di IA. L’uso e la conservazione dei dati dipendono dai relativi termini di servizio e dalle informative sulla privacy.'],
    ['Rischi per i file','Se concedi separatamente a un’app di IA il permesso di scrittura, potrebbe modificare o eliminare per errore gli originali tramite altri strumenti. Fai una copia di sicurezza e verifica percorsi e operazioni prima di autorizzarle.'],
    ['Consumi e costi','I servizi di IA consumano token e possono comportare costi. OpenMailStudio non fornisce token né crediti per l’IA. Si applicano le tariffe del tuo fornitore.']
  ],
  pt:[
    'Antes de usar o MCP','Entendi. Não mostrar novamente.','Continuar',
    'Não foi possível salvar a opção. Tente novamente ou desmarque a caixa para continuar.',
    ['Caixas originais somente para leitura','O OpenMailStudio processa emails neste computador. Ele não altera nem exclui os arquivos OST ou PST originais e não envia arquivos a nenhum servidor.'],
    ['Tratamento de dados pelos aplicativos de IA','ChatGPT (Codex), Claude Desktop e DeepSeek Harness podem enviar mensagens, anexos e outros dados aos servidores dos respectivos provedores de IA. O uso e a retenção seguem os termos de serviço e as políticas de privacidade de cada provedor.'],
    ['Riscos para os arquivos','Se você também permitir que um aplicativo de IA grave arquivos, ele poderá alterar ou excluir os originais por engano com outras ferramentas. Faça backup dos arquivos importantes e confira os caminhos e as ações antes de autorizá-las.'],
    ['Consumo e custos','Os serviços de IA consomem tokens e podem gerar cobranças. O OpenMailStudio não fornece tokens nem créditos de IA. Aplicam-se as tarifas do seu provedor.']
  ]
};

export function noticeText(lang='en'){
  const [title,remember,enter,error,...sections]=notices[lang]||notices[lang.split('-')[0]]||notices.en;
  return {title,remember,enter,error,sections};
}
