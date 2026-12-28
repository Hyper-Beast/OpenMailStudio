# OpenMailStudio development

Read `README.md` and `DEVELOPMENT.md` before editing. The application and its engine live
in the same Git repository. Develop the converter in `engine/` and build from the root.
The standalone OST2PST repository is archived. Keep licensing for first-party changes
at `GPL-3.0-only` and preserve third-party notices. Use isolated synthetic data and
separate client directories for MCP tests. Leave installed clients and registrations alone.

## Runtime and architecture

- C++20, Windows x64, MSVC /W4, no Outlook/MAPI/account/network requirement for conversion.
- Keep dependency direction `cli → msg → ltp → ndb → util`; `msg → writer → ltp/ndb` is allowed.
  NDB stays format-only. Writer receives parsed values and never reads a source OST handle.
- Public interfaces live in `include/openmailstudio` and `engine/include/openmailstudio`.
  Internal helpers stay in their owning source layer.
- GUI view/process dependencies stay in `src/gui`; reuse the versioned CLI event protocol. Do not
  change format/writer/staging semantics to fix a UI issue. Success requires terminal, exit and report
  agreement. Preserve paths, run identity and results when changing language. Check all ten locales.
- Use existing `Status`/`Result<T>` and absolute field offsets for corrupt-input diagnostics.
  Propagate failures through library, caller, CLI and report. Output I/O failure is not a corrupt item.
- Transfer ownership with `Result<T>::take()`; `value()` is const and moving its members can copy.

## Format evidence

- Obtain/open the official reference before adding offsets or interpretations; do not guess.
  DEVELOPMENT lists authoritative links. Search headings and read relevant sections rather than
  loading an entire specification. Cite MS-PST sections or the exact libpff heading beside constants.
- A 4K input is not a 512-byte PST layout. Do not infer block counts from `bidNextB`, use a
  source field as proof of output compatibility or infer roles from folder display names.
- Before claiming a layout is undocumented, search both MS-PST and libpff format notes for its
  structure and field names. If both are silent, write “inferred from one sample, not in MS-PST
  or libpff notes”. A sample observation is never a universal format requirement.
- Stop and retain a small reproduction if a count only works after an invented shift/multiplier,
  a field exceeds its referent's bounds, or a heuristic is needed to choose a spec field's meaning.
  Suspect our decoder first. Do not add CRC-matching, interpretation guessing or relaxed checks.
- After three failed attempts on the same issue, document the blocker and escalate rather than
  patching around it. Unknown content stays unknown; green counts cannot justify data loss.

## Data, privacy and recovery

- Never commit OST/PST files, extracted mail, recipients, subjects, attachments, private logs,
  credentials or local mailbox paths. `.gitignore` is a convenience, not proof of privacy.
- Public fixtures are generated from synthetic patterns/public spec examples in the build tree.
  Add code-generated minimal reproductions, not excerpts from a real mailbox.
- For authorized private comparisons, use a frozen copy and record its SHA-256 locally. Outlook
  can change an OST without changing its size; compare revisions on the same snapshot.
- Preserve failed/accepted evidence locally. Outlook tests use a separate output copy; never
  open or repair the immutable comparison authority. Keep raw logs out of public commits.
- Resume binds source hash/size, converter hash, profile, options and destination. Do not weaken
  identity checks or delete unknown state. Retain existing output protection and item transactions.

## Build and check

Use the root [build instructions](README.md#build-and-test) and the [targeted checks](DEVELOPMENT.md#application-only-checks).
Build the corresponding test executables before running CTest. Use `scripts/check_layers.sh`
in Git Bash with ripgrep installed. Check the staged changes for private data, generated
outputs, and whitespace errors before committing.
