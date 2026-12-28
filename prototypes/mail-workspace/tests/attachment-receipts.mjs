import assert from 'node:assert/strict';

// MIME order alone is not an OST attachment identity. When the input also has
// a source binding for each displayed card, verify those in addition to multiplicity.
export function verifySavedAttachments(sample, files) {
  assert.equal(files.length,sample.files.length);
  assert.deepEqual(files.map(f=>f.sha256).sort(),[...sample.digests].sort());
  assert.equal(new Set(files.map(f=>f.attachment)).size,files.length);
  if(sample.cards!==undefined){
    assert.deepEqual(files.map(({attachment,sha256})=>({attachment,sha256})),sample.cards);
  }
}
