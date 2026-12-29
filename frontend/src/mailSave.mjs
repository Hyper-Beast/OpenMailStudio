export function isItemExportFailure(error,format) {
  if(error.kind==='io' || /canceled|source_changed|stale_session/.test(error.message))return false;
  return ['corrupt','bad-crc','bad-field','bad-signature','truncated'].includes(error.kind) ||
    /^(eml_export\.|export\.(normal|incomplete|content|read|name)|msg_export\.)/.test(error.message) ||
    (error.kind==='unsupported' && format==='msg' && error.message.startsWith('candidate.'));
}

export function mailSaveFailure(code) {
  if(code==='eml_export.header_control')return {key:'batchHeaderControl',level:'alert',code};
  if(code==='eml_export.date')return {key:'batchDate',level:'alert',code};
  if(code==='canceled' || code==='browse.canceled') return {key:'mailSaveCanceled',level:'status'};
  if(code==='output.disk_full') return {key:'mailDiskFull',level:'alert',code};
  if(code==='export.destination_changed') return {key:'destination_changed',level:'alert',code};
  if(/^(recovery\.record_limit|browse\.resource_limit|staged_plan\.(resident_graph|assembly_count)|export\.output_limit)$/.test(code)) return {key:'mailboxCapacity',level:'alert',code};
  const key=code==='export.publication_unknown'?'mailPublicationUnknown':/source_changed|stale_session/.test(code)?'viewer_source_changed':
    code==='worker_failed'?'viewer_worker_failed':/exists/.test(code)?'attachmentExists':
    /eml_export|export\.(normal|incomplete|content|read|name)/.test(code)?'mailUnsupported':'mailSaveFailed';
  return {key,level:'alert',code:/^[a-zA-Z0-9_.-]{1,128}$/.test(code)?code:undefined};
}
export function batchReason(code,format) {
  if(/exists/.test(code))return 'batchExists';
  if(code==='export.report_write')return 'batchReportError';
  if(code==='eml_export.charset'||code==='export.subject_encoding')return 'batchEncoding';
  if(code==='browse.folder_incomplete'||code==='browse.folder_changed')return 'batchFolderError';
  if(['export.write','export.directory_write','pdf.write','pdf.publish'].includes(code))return 'batchWrite';
  if(code==='pdf.limit')return 'pdfLimit';
  const {key}=mailSaveFailure(code);
  if((key==='mailUnsupported'&&format!=='eml')||/^(candidate\.|msg_export\.|pdf\.attachment)/.test(code))return 'batchUnsupported';
  return key;
}
const noticeKeys={
  'eml_export.subject_cleaned':'mailSubjectCleaned',
  'eml_export.display_name_cleaned':'mailDisplayNameCleaned',
  'eml_export.attachment_name_cleaned':'mailAttachmentNameCleaned',
  'eml_export.address_missing':'mailAddressMissing',
  'eml_export.address_non_smtp':'mailAddressNonSmtp',
  'eml_export.address_resolution_incomplete':'mailAddressResolutionIncomplete',
  'eml_export.recipient_table_absent':'mailRecipientsAbsent',
  'eml_export.rtf_body':'mailRtfBody',
  'eml_export.source_record':'mailSourceRecord',
  'eml_export.identifier_mapped':'mailIdentifierMapped',
  'eml_export.ole_attachment':'mailOleAttachment',
  'eml_export.source_resource_missing':'mailSourceResourceMissing',
  'eml_export.message_template':'mailMessageTemplate',
  'eml_export.transport_line_archived':'mailTransportLineArchived',
  'eml_export.protected_content':'mailProtectedContent',
  'eml_export.calendar_exception_content_absent':'mailCalendarExceptionContentAbsent',
  'eml_export.calendar_timezone_metadata':'mailCalendarTimezoneMetadata',
};
export function mailSaveResult(reply) {
  if(reply.status==='dismissed') return null;
  if(reply.data?.format==='msg') return {key:'msgSaved'};
  const notices=Array.isArray(reply.data?.notices)?[...new Set(reply.data.notices.filter(code=>Object.hasOwn(noticeKeys,code)))]:[];
  return notices.length?{key:'mailSavedWithNotes',level:'warning',notices:notices.map(code=>noticeKeys[code])}:{key:'mailSaved'};
}
