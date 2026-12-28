"""Audit /analyze coverage from the shipping target's generated VS projects and Release CL tlogs.

Run on Windows after building OpenMailStudio in a fresh MSVC analysis tree.
Print one TSV row per (target, source); fail on any missing command or required flag.
"""
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


def audit(build):
    pending = [build / "OpenMailStudio.vcxproj"]
    seen = set()
    for project in pending:
        if project in seen:
            continue
        seen.add(project)
        tree = ET.parse(project)
        def includes(name,project=project,tree=tree):
            return [(project.parent / el.attrib["Include"]).resolve()
                    for el in tree.findall(f".//{{*}}ItemGroup/{{*}}{name}[@Include]")]
        pending.extend(includes("ProjectReference"))
        sources = sorted(includes("ClCompile"))
        if not sources:
            continue
        commands = {}
        for tlog in (project.parent / (project.stem + ".dir") / "Release").glob("*.tlog/CL.command.1.tlog"):
            lines = iter(tlog.read_text(encoding="utf-16").splitlines())
            for line in lines:
                if line.startswith("^"):
                    flags = next(lines).lower().split()
                    for source in line[1:].split("|"):
                        commands[Path(source)] = flags
        for source in sources:
            flags = commands.get(source, [])
            if not {"/analyze", "/analyze:external-", "/w4", "/mt", "/ehsc"} <= set(flags):
                raise ValueError(f"Missing analysis command or flags: {project.stem}: {source}")
            yield project.stem, source


if __name__ == "__main__":
    rows = sorted(audit(Path(sys.argv[1]).resolve()))
    if not rows:
        sys.exit("No shipping C++ units found")
    root = Path(__file__).resolve().parents[2]
    for target, source in rows:
        print(target, source.relative_to(root) if root in source.parents else source, sep="\t")
    targets = {target for target, _ in rows}
    print(f"{len(rows)} units in {len(targets)} targets", file=sys.stderr)
