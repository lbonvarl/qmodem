#!/usr/bin/env python3
"""Release notes for a version, from CHANGELOG.md (used by .github/workflows/release.yml).

    tools/release-notes.py X.Y.Z owner/repo [CHANGELOG.md]

Prints the section's summary paragraph, the download instructions, then the section's
entries. CHANGELOG lines are wrapped at 100 columns; GitHub release notes render every
newline as a line break, so continuation lines are joined. Links to docs/ point at the tag.
"""
import re
import sys


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    version, repo = sys.argv[1], sys.argv[2]
    changelog = sys.argv[3] if len(sys.argv) == 4 else "CHANGELOG.md"

    section, inside = [], False
    for line in open(changelog, encoding="utf-8").read().split("\n"):
        if line.startswith(f"## [{version}]"):
            inside = True
            continue
        if inside and line.startswith("## ["):
            break
        if inside:
            section.append(line)
    if not inside:
        sys.exit(f"CHANGELOG has no section for {version}")

    lines = []
    for line in section:
        if line.startswith("  ") and lines and lines[-1].strip():
            lines[-1] = lines[-1].rstrip() + " " + line.strip()  # continuation of the line above
        else:
            lines.append(line)
    summary = []
    while lines and not lines[0].startswith("#"):
        line = lines.pop(0)
        if line.strip():
            summary.append(line)
    entries = "\n".join(lines).strip()
    entries = re.sub(r"\]\((docs/[^)]*)\)", rf"](https://github.com/{repo}/blob/v{version}/\1)", entries)

    tick = "`"
    downloads = f"""## Downloads

- **Arch Linux:** {tick}sudo pacman -U qmodem-{version}-1-x86_64.pkg.tar.zst{tick}, or {tick}qmodem-{version}-1-aarch64.pkg.tar.zst{tick} on Arch Linux ARM
- **macOS:** {tick}qmodem-{version}-macos.zip{tick}, a universal {tick}qmodem.app{tick} (Apple silicon and Intel, macOS 12 or later) with {tick}qmodemctl{tick} and {tick}qmodem-sim{tick} inside. It is signed ad hoc, not notarized: download it with {tick}gh{tick} (no quarantine), or run {tick}xattr -dr com.apple.quarantine qmodem.app{tick} after a browser download.
  ```sh
  gh release download v{version} --repo {repo} --pattern 'qmodem-*-macos.zip'
  ditto -x -k qmodem-{version}-macos.zip .
  qmodem.app/Contents/MacOS/qmodemctl ports
  ```
"""
    parts = []
    if summary:
        parts.append(" ".join(summary) + "\n")
    parts.append(downloads)
    parts.append(entries + "\n")
    sys.stdout.write("\n".join(parts))


if __name__ == "__main__":
    main()
