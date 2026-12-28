"""Compare the C++ HTML projection to the actual Unicode body stream of synthetic Outlook saves.

Use classic Outlook, pywin32 and olefile. Creates transient unsent MailItems;
SaveAs writes only temporary MSGs. No inspectors, MailItem.Save or Send.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

import olefile
from win32com.client import Dispatch


def main(probe):
    cases = [
        "<p>A</p>", "<p>A</p><p>B</p>", "<p>A</p><hr><p>B</p>",
        "<p>A</p><p></p><p>B</p>", "<p>first<br>second</p>", "<p>last<br></p>",
        '<p>before</p><p><img src="cid:sample" alt="art"></p><p>after</p>',
        '<p style="margin:0">A</p><p style="margin:0">B</p>',
        "<p>A&nbsp;B &amp; C &lt;D&gt;</p>",
        "<table><tr><th colspan='2'>A</th><th>B</th></tr><tr><td>X</td><td>Y</td></tr></table><p>end</p>",
        "<ol><li>A<ul><li>B</li><li>C</li></ul></li><li>D</li></ol><p>end</p>",
        "<div>A<br>B</div><blockquote><p>q</p><blockquote>qq</blockquote></blockquote><p>end</p>",
        "<p>常用 <b>字体</b>、<sub>下标</sub>、<sup>上标</sup>。</p>",
        "<p> " + ("alpha  beta " * 100) + "</p>",
    ]
    app = Dispatch("Outlook.Application")
    with tempfile.TemporaryDirectory() as td:
        for i, content in enumerate(cases):
            html = "<!doctype html><html><head></head><body>" + content + "</body></html>"
            path = Path(td) / f"{i}.msg"
            m = app.CreateItem(0)
            try:
                m.Subject = "Synthetic HTML projection"
                m.HTMLBody = html
                m.SaveAs(str(path), 9)
            finally:
                m.Close(1)  # olDiscard
                del m
            with olefile.OleFileIO(path) as o:
                expected = o.openstream("__substg1.0_1000001F").read()
            actual = subprocess.run([probe], input=html.encode(), capture_output=True, timeout=10)
            assert actual.returncode == 0 and actual.stdout.decode().encode("utf-16-le") == expected, i
        # Check the C++ writer's entire LZFu result, not just decompression
        # or an Outlook-computed body. Inputs are generated, never mailbox data.
        rtf_cases=[cases[k] for k in (0, 1, 2, 4, 6, 9, 10, 12)]
        for i, content in enumerate(rtf_cases):
            html="<!doctype html><html><head></head><body>"+content+"</body></html>"
            path=Path(td)/f"rtf-{i}.msg"
            item=app.CreateItem(0)
            try:
                item.InternetCodepage=936
                item.HTMLBody=html
                item.SaveAs(str(path),9)
            finally:
                item.Close(1)
                del item
            with olefile.OleFileIO(path) as o:
                expected=o.openstream("__substg1.0_10090102").read()
            actual=subprocess.run([probe,"--rtf936"],input=html.encode("cp936"),
                                  capture_output=True,timeout=10)
            assert actual.returncode==0 and actual.stdout==expected, ("packed RTF",i)
    print(f"{len(cases)} synthetic Outlook saves: on-disk Unicode plain body matches")
    print(f"{len(rtf_cases)} synthetic CP936 Outlook saves: entire compressed RTF matches")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("probe", type=Path)
    main(p.parse_args().probe.resolve())
