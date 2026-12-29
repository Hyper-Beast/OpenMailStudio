# OpenMailStudio tests for email rendering, search and EML export

[Classic Outlook comparison](#classic-outlook-rendering-tests) · [Side-by-side examples](#side-by-side-examples) · [Search and EML export](#what-did-the-tests-show) · [Reproduction steps](#how-to-repeat-the-verification-run)

## Classic Outlook rendering tests

The December 24, 2026 audit covers three rounds of testing during development of the reader that OpenMailStudio inherited from MailArchive Pro. We verified that the [HTML](../src/msg/body_html.cpp) and [RTF](../src/msg/body_rtf.cpp) processing code in OpenMailStudio 1.0.0 matches the earlier implementation after project renaming. The reading pane has since changed. We rechecked the saved results and captured the [four examples below](#side-by-side-examples) with OpenMailStudio. We did not rerun the full historical sample on this release.

| Round | Message samples | Screenshot pairs | Visual checks | Confirmed pairs showing the same passage |
| --- | ---: | ---: | ---: | ---: |
| Pilot | 100 | 100 | 200 | Separate criteria |
| Second round | 1,000 | 1,553 | 3,106 | 1,362 |
| Third round, five batches | 5,000 | 7,604 | 15,208 | 6,739 |
| **Total** | **6,100** | **9,257** | **18,514** | **8,101 across rounds 2 and 3** |

**How were the screenshots compared?** Each pair showed a message in classic Outlook and the reader. A local vision model checked for problems such as missing images, hidden text and shifted columns. It reviewed each pair twice, reversing the image order on the second pass. We counted a pair only when both PNGs had start and end markers and both checks finished. We excluded duplicate progress records and follow-up captures after fixes.

**What do the counts mean?** Long messages could span several pairs. The same message could appear in multiple rounds. Of the 9,157 pairs in the last two rounds, 8,101 were confirmed to show corresponding parts of the message. For 1,056 pairs this remained uncertain. A pair can show the same passage and still have layout differences. These counts cannot establish a rendering accuracy or failure rate.

### Separate layout and image checks

These samples can overlap the comparison rounds. We count them separately.

| Check | Result |
| --- | --- |
| Fit to window | We tested 441 samples in six window states each. In the initial fit-to-window view, horizontal overflow greater than two pixels fell from **3 samples to 0** after fixes. |
| Inline images | Of 316 Outlook reference samples, 306 had both matching source image bytes and a confirmed image in the reader. The other 10 lacked confirmation of both conditions together. |
| Final layout regression | 5,614 samples in two window states and 452 in seven produced **14,392 layout records across 6,066 distinct sample IDs**. |

### Side-by-side examples

Each row shows the same fictional MSG file in both readers. The left column uses saved classic Outlook WordEditor captures. For the right column we opened the same files with OpenMailStudio's workspace and captured the [WebView2 message body](../src/gui/offline_preview.cpp). Both columns use the same display width. These four examples are separate from the historical tests. The original test messages and screenshots remain private.

| Classic Outlook | OpenMailStudio |
| --- | --- |
| <img width="420" src="screenshots/rendering/outlook-table.png" alt="Weekly dispatch report with alternating row colors in classic Outlook"> | <img width="420" src="screenshots/rendering/openmailstudio-table.png" alt="Weekly dispatch report with alternating row colors in OpenMailStudio"> |
| <img width="420" src="screenshots/rendering/outlook-thread.png" alt="Three replies with colored backgrounds in classic Outlook"> | <img width="420" src="screenshots/rendering/openmailstudio-thread.png" alt="Three replies with colored backgrounds in OpenMailStudio"> |
| <img width="420" src="screenshots/rendering/outlook-image.png" alt="Inline chart of seven days of dispatches in classic Outlook"> | <img width="420" src="screenshots/rendering/openmailstudio-image.png" alt="Inline chart of seven days of dispatches in OpenMailStudio"> |
| <img width="420" src="screenshots/rendering/outlook-quote.png" alt="Price quote with unit prices and a total in classic Outlook"> | <img width="420" src="screenshots/rendering/openmailstudio-quote.png" alt="Price quote with unit prices and a total in OpenMailStudio"> |

The reply thread shows a visible difference. Outlook indents each earlier reply farther to the right. OpenMailStudio keeps the left edges aligned and varies the right edges. In the weekly report, both readers keep the numeric columns right-aligned.

## What did the tests show?

The following measurements cover local searches and EML exports from **synthetic Unicode PSTs** with the [portable Windows x64 release](https://github.com/Hyper-Beast/OpenMailStudio/releases/tag/v1.0.0). No personal mailbox, network account, Outlook installation or AI provider was used for these operations.

| Input | Operation | First run | Verification run |
| --- | --- | --- | --- |
| 80,266,240 bytes, 40,000 messages | Search including message bodies | 1.968, 2.016, 2.026 s | 1.699, 1.936, 1.889 s |
| 11,445,248 bytes, 10,000 messages in 40 folders | Export plain-text messages without attachments | 10,000 EML files in 36.175 s | 10,000 EML files in 37.197 s |
| 20,079,616 bytes, 10,000 minimal search records | Attempt EML export with incomplete headers | 0 files, 10,000 unsupported | 0 files, 10,000 unsupported |

- **Search.** The [search generator](../tests/scale_fixture.h) cycles through plain text, HTML and compressed RTF. It inserts `BodyProbe` into every 239th body starting at index zero. All six count queries returned 168 with complete coverage. We checked the total only. This test does not establish the identity of every match.
- **Export.** The [dense mailbox generator](../tests/scale_mailbox_fixture.h) creates short, numbered messages. Both exports reported zero unsupported records, read failures, write failures and remaining items. On the verification run, Python parsed every saved file and matched the subject and plain-text body to each expected number from 1 through 10,000, trimming outer whitespace from the body. This check excludes other headers and attachment fidelity.
- **Why could a searchable record fail to export?** The minimal search records omit sender addresses and submission times. The [EML header writer](../src/msg/eml_headers.cpp) requires a valid send time for ordinary standalone mail. The export report classified every record as unsupported and returned `partial`. This case illustrates why you should check the saved count even when a search returns all messages. It does not isolate the effect of any one header or body format.

Large Exchange OST conversion, Outlook acceptance, SCANPST checks and graphical interface startup were outside this test. [OST2PST publishes separate conversion measurements](https://github.com/Hyper-Beast/OST2PST#measured-results).

## Environment and timing

- OpenMailStudio 1.0.0 x64, [source at 251fbbc](https://github.com/Hyper-Beast/OpenMailStudio/tree/251fbbc2a6453b095a8be5fb026aa1d53ec4477c), standard portable ZIP. Executable SHA-256 `de0c018ea7b2aa8785272a1198894c9dddc2d81684611876b9e88a9a6eace43b`.
- Windows 11 Pro for Workstations x64, build 26300, AMD Ryzen Threadripper PRO 5955WX, 16 cores, 32 logical processors, 256 GiB RAM.
- Inputs and output directories on the same local volume. Files were generated shortly before the test. Caches were left intact. Each set of three searches used a single client session.
- Python `time.perf_counter()` measured each local MCP request through the final response, including polling. Setup, fixture generation and output verification were excluded. Export timing also excludes the initial unfiltered search. File size, content, storage and cache state can substantially change timings.

## How to repeat the verification run

Follow the [build instructions](../README.md#build-and-test) at the tested revision to build the two fixture generators. Download the standard portable ZIP. Save the code below as `verify_mail.py` in the repository root and run it in a fresh Python process with the ZIP path as its argument.

```powershell
python verify_mail.py .\OpenMailStudio-1.0.0-x64.zip
```

The script uses the repository's [local test client](../tests/mcp_test.py). It creates a temporary profile for the child process and a separate output directory for each export. Temporary files are removed when the script exits.

```python
from email import policy
from email.parser import BytesParser
from pathlib import Path
import os, subprocess, sys, tempfile, time, uuid, zipfile

sys.path.insert(0, str(Path("tests").resolve()))
from mcp_test import Client

build = Path("build/OpenMailStudio").resolve()
tools = build / "tests/Release"
archive = Path(sys.argv[1])
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root = Path(tmp)
    for key in ("APPDATA", "LOCALAPPDATA", "CODEX_HOME", "USERPROFILE"):
        os.environ[key] = str(root / key)
        (root / key).mkdir()
    reg = root / "LOCALAPPDATA/OpenMailStudio/McpDev/codex.registration"
    reg.parent.mkdir(parents=True)
    token = str(uuid.uuid4())
    reg.write_text(token, encoding="ascii")
    with zipfile.ZipFile(archive) as z:
        exe = z.extract("OpenMailStudio-1.0.0-x64/OpenMailStudio.exe", root)

    def measure(tool, **args):
        start = time.perf_counter()
        r = client.call(tool, **args)
        if r["status"] in ("queued", "running", "cancelling"):
            r = client.wait(**r)
        elapsed = time.perf_counter() - start
        keys = ("total", "coverage", "status", "saved", "unsupported",
                "readFailed", "writeFailed", "remaining")
        print(tool, round(elapsed, 3), {k: r[k] for k in keys if k in r}, flush=True)
        return r

    for name, builder, flag, count in [
        ("search", "browse", "--scale", 40000),
        ("dense", "cli", "--dense-mailbox", 10000),
        ("minimal", "browse", "--scale", 10000),
    ]:
        path = root / (name + ".pst")
        subprocess.run([tools / (builder + "_fixture_builder.exe"),
                        path, flag, str(count)], check=True)
        print(name, path.stat().st_size, flush=True)
        with Client(exe, token) as client:
            if name == "search":
                for _ in range(3):
                    r = measure("search_messages", sources=[str(path)],
                                view="count", query="BodyProbe", includeBody=True)
                    assert r["total"] == 168 and r["coverage"] == "complete"
                continue
            r = measure("search_messages", sources=[str(path)], view="count")
            assert r["total"] == count
            out = root / name
            e = measure("export_messages", resultId=r["resultId"], format="eml",
                        directory=str(out), requestId=str(uuid.uuid4()))
            files = list(out.rglob("*.eml"))
            print("Files on disk", len(files), flush=True)
            assert len(files) == e["saved"]
            if name == "dense":
                seen = set()
                for f in files:
                    m = BytesParser(policy=policy.default).parsebytes(f.read_bytes())
                    i = int(str(m["Subject"]).split()[-1])
                    assert str(m["Subject"]) == f"Scale message {i}"
                    body = m.get_body(preferencelist=("plain",)).get_content()
                    assert body.strip() == f"Synthetic recovery test message {i}"
                    seen.add(i)
                assert len(files) == count and seen == set(range(1, count + 1))
                print("Verified all subjects and plain-text bodies", flush=True)
```
