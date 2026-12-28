// Fictional editorial correspondence. IDs, not display names, identify items in this demo.
export const source = 'Northline.ost';
export const folders = [
  { id: 'inbox', count: 148 }, { id: 'sent', count: 8 }, { id: 'projects', count: 3 },
  { id: 'pier', parent: 'projects', count: 12 }, { id: 'archive', count: 24 },
  { id: 'empty', count: 0 }, { id: 'samples', count: 7 },
];
const notes = [
  ['Mira Lin', 'North Pier · 现场手记', 'The morning walk at North Pier is complete. I’ve collected our field notes for the next edition.', 'Field notes from the pier'],
  ['Eli Park', 'Contact sheets from the blue hour', 'I marked the six frames from the west entrance. The last pair has the clearest view of the tide line.', 'Photography'],
  ['Noor Vale', 'A small change to the route', 'Let’s start at the ticket hall and follow the blue tiles along the quay.', 'Walking route'],
  ['Ada Chen', '校样确认 · November edition', '第二轮校样已整理好。请对照目录，确认地名和日期。', '校样记录'],
  ['Jon Bell', 'Paper stock for the field guide', 'The uncoated samples arrived this morning. I set aside two weights for the next print review.', 'Print desk'],
  ['Iris Ko', 'Wayfinding sketches, revised', 'Here are the revised sign positions for the path between the two reading rooms.', 'Sketchbook'],
  ['Sol Reed', 'Friday’s listening session', 'The sound desk has reserved the quiet room for the listening session on Friday.', 'Listening room'],
  ['Mira Lin', 'Index cards for the archive', 'The last set of index cards is ready to file under the November collection.', 'Archive notes'],
];
const edgeStates = ['missing', 'corrupt', 'partial', 'rtf', 'emptyBody', 'html', 'metadata'];
const edgeSubjects = ['Missing local copy', 'Unreadable note', 'Partial field transcript',
  'RTF-only invitation', 'An empty postcard', 'HTML dispatch · text edition', 'Attachment inventory'];
const to = 'Studio Desk <desk@example.invalid>';
const cc = 'Field Editors <editors@example.invalid>';
export const items = new Map();
export const lists = Object.fromEntries(folders.map(({ id: folder, count }) => {
  const ids = Array.from({ length: count }, (_, i) => {
    const n = folder === 'inbox' ? i : i + folders.findIndex(f => f.id === folder);
    const [person, topic, excerpt, category] = notes[n % notes.length];
    const id = folder + ':' + i;
    const state = folder === 'samples' ? edgeStates[i] : 'ok';
    const subject = folder === 'samples' ? edgeSubjects[i] : topic + (n >= notes.length ? ' / ' + (1 + Math.floor(n / notes.length)) : '');
    // The list gets summaries only. No body or attachment payload is in this index.
    items.set(id, { id, folder, person, subject, category, state, to, cc,
      address: person.toLowerCase().replace(' ', '.') + '@example.invalid',
      date: Date.UTC(2026, 10, 24, 10, 42) - i * 5640000,
      excerpt: ['ok','html','partial','metadata'].includes(state) ? excerpt : '',
      hasAttachment: i % 6 === 0 || state === 'metadata',
      color: n % notes.length });
    return id;
  });
  return [folder, ids];
}));

export function readBody(item) {
  if (['missing', 'corrupt', 'rtf', 'emptyBody'].includes(item.state)) return '';
  if (item.state === 'partial') return 'Coastal typography · 海岸排印。Only the first sheet of the field transcript is available.';
  if (item.id === 'inbox:0') return [
    'Hello team,',
    item.excerpt,
    'At the old ticket hall, the painted lettering is still visible above the east doors. The attached route sheet marks the three stops we discussed: the ticket hall, the footbridge and the reading room.',
    '排印笔记：下一版请保留码头入口的手绘字样。The contact sheet will follow after Friday’s edit.',
    'Thank you,\nMira',
  ].join('\n\n');
  return ['Studio team,', item.excerpt, 'Filed for the Northline Studio collection.\n' + item.person].join('\n\n');
}
export function attachments(item) {
  if (!item.hasAttachment || item.state === 'metadata') return [];
  return [{ name: 'North-Pier-route.pdf', size: '248 KB' }];
}
export const stateText = { missing: 'viewer_missing', corrupt: 'viewer_corrupt',
  partial: 'viewer_simplified_partial', rtf: 'viewer_rtf', emptyBody: 'viewer_empty_body',
  html: 'preview_unavailable', metadata: 'viewer_metadata_unavailable' };
