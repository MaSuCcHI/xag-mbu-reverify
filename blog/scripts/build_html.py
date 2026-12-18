#!/usr/bin/env python3
"""Build the article Markdown into a standalone HTML page for GitHub Pages.

Dependency-free: handles the subset of Markdown used in the article
(headings, paragraphs, lists, tables, fenced code, images, links,
bold, inline code, raw HTML lines such as <details>).

Usage: python3 build_html.py <article.md> <out_dir> <images_dir>
"""
import html
import re
import shutil
import sys
from pathlib import Path

CSS = """
:root { --fg:#222; --muted:#666; --bg:#fff; --line:#e3e3e3; --code:#f6f8fa; --link:#0b62c4; }
@media (prefers-color-scheme: dark) {
  :root { --fg:#e6e6e6; --muted:#9a9a9a; --bg:#16181b; --line:#33373c; --code:#202328; --link:#6cb2ff; }
  img[src$=".svg"], img[src$=".png"] { background:#fff; border-radius:6px; padding:6px; }
}
* { box-sizing:border-box; }
body { margin:0; background:var(--bg); color:var(--fg);
  font-family:-apple-system,BlinkMacSystemFont,"Hiragino Sans","Noto Sans JP","Yu Gothic UI",sans-serif;
  line-height:1.85; font-size:17px; }
main { max-width:760px; margin:0 auto; padding:48px 20px 96px; }
h1 { font-size:2em; line-height:1.35; margin:0 0 8px; }
.meta { color:var(--muted); font-size:.9em; margin-bottom:40px; }
h2 { font-size:1.45em; margin:56px 0 16px; padding-bottom:6px; border-bottom:1px solid var(--line); }
h3 { font-size:1.2em; margin:36px 0 12px; }
p, ul, ol, table, pre, details, figure { margin:0 0 20px; }
ul, ol { padding-left:1.5em; } li { margin:4px 0; }
a { color:var(--link); }
code { font-family:SFMono-Regular,Consolas,"Liberation Mono",monospace; font-size:.88em;
  background:var(--code); padding:1px 5px; border-radius:4px; }
pre { background:var(--code); padding:14px 16px; border-radius:8px; overflow-x:auto; line-height:1.5; }
pre code { background:none; padding:0; font-size:.85em; }
table { border-collapse:collapse; width:100%; font-size:.92em; display:block; overflow-x:auto; }
th, td { border:1px solid var(--line); padding:6px 10px; text-align:left; vertical-align:top; }
th { background:var(--code); }
figure { text-align:center; }
figure img { max-width:100%; height:auto; }
figcaption { color:var(--muted); font-size:.88em; margin-top:6px; }
details { border:1px solid var(--line); border-radius:8px; padding:10px 16px; }
details[open] summary { margin-bottom:12px; }
summary { cursor:pointer; font-weight:600; }
nav.toc { border:1px solid var(--line); border-radius:8px; padding:12px 20px; margin-bottom:40px; font-size:.92em; }
nav.toc ol { margin:6px 0 0; }
footer { color:var(--muted); font-size:.85em; margin-top:64px; border-top:1px solid var(--line); padding-top:16px; }
"""


def inline(text):
    codes = []

    def keep_code(m):
        codes.append("<code>" + html.escape(m.group(1)) + "</code>")
        return f"\x00{len(codes) - 1}\x00"

    text = re.sub(r"`([^`]+)`", keep_code, text)
    # raw inline HTML is not used in the article, so escape everything else
    text = html.escape(text, quote=False)
    text = re.sub(r"!\[([^\]]*)\]\(([^)]+)\)",
                  lambda m: f'<img src="{m.group(2)}" alt="{m.group(1)}">', text)
    text = re.sub(r"\[([^\]]+)\]\(([^)]+)\)",
                  lambda m: f'<a href="{m.group(2)}">{m.group(1)}</a>', text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    return re.sub(r"\x00(\d+)\x00", lambda m: codes[int(m.group(1))], text)


def slug(i):
    return f"s{i}"


def convert(md):
    lines = md.splitlines()
    out, toc = [], []
    title = ""
    i, n, sec = 0, len(lines), 0
    para = []

    def flush():
        if para:
            out.append("<p>" + "<br>\n".join(inline(x) for x in para) + "</p>")
            para.clear()

    while i < n:
        line = lines[i]
        s = line.strip()
        if s.startswith("```"):
            flush()
            lang = s[3:].strip()
            body = []
            i += 1
            while i < n and not lines[i].strip().startswith("```"):
                body.append(lines[i])
                i += 1
            cls = f' class="language-{lang}"' if lang else ""
            out.append(f"<pre><code{cls}>" + html.escape("\n".join(body)) + "</code></pre>")
            i += 1
            continue
        if not s:
            flush()
            i += 1
            continue
        m = re.match(r"^(#{1,3})\s+(.*)$", s)
        if m:
            flush()
            level, text = len(m.group(1)), m.group(2)
            if level == 1:
                title = text
            else:
                sec += 1
                if level == 2:
                    toc.append((slug(sec), text))
                out.append(f'<h{level} id="{slug(sec)}">{inline(text)}</h{level}>')
            i += 1
            continue
        if s.startswith("<details") or s.startswith("</details") or s.startswith("<summary"):
            flush()
            out.append(s)  # trusted: written by the author
            i += 1
            continue
        m = re.match(r"^!\[([^\]]*)\]\(([^)]+)\)$", s)
        if m:
            flush()
            cap = html.escape(m.group(1))
            out.append(f'<figure><img src="{m.group(2)}" alt="{cap}" loading="lazy">'
                       f"<figcaption>{cap}</figcaption></figure>")
            i += 1
            continue
        if s.startswith("|"):
            flush()
            rows = []
            while i < n and lines[i].strip().startswith("|"):
                rows.append([c.strip() for c in lines[i].strip().strip("|").split("|")])
                i += 1
            head, body = rows[0], [r for r in rows[1:] if not re.match(r"^:?-{2,}", r[0] or "--")]
            t = ["<table><thead><tr>" + "".join(f"<th>{inline(c)}</th>" for c in head) + "</tr></thead><tbody>"]
            for r in body:
                t.append("<tr>" + "".join(f"<td>{inline(c)}</td>" for c in r) + "</tr>")
            out.append("\n".join(t) + "</tbody></table>")
            continue
        m = re.match(r"^(\s*)([-*]|\d+\.)\s+(.*)$", line)
        if m:
            flush()
            ordered = m.group(2)[0].isdigit()
            tag = "ol" if ordered else "ul"
            items = []
            while i < n:
                mm = re.match(r"^(\s*)([-*]|\d+\.)\s+(.*)$", lines[i])
                if mm and len(mm.group(1)) == 0:
                    items.append([mm.group(3), []])
                elif mm and items:
                    items[-1][1].append(mm.group(3))
                elif lines[i].startswith("  ") and lines[i].strip() and items:
                    items[-1][0] += " " + lines[i].strip()
                else:
                    break
                i += 1
            parts = [f"<{tag}>"]
            for head, subs in items:
                sub = ""
                if subs:
                    sub = "<ul>" + "".join(f"<li>{inline(x)}</li>" for x in subs) + "</ul>"
                parts.append(f"<li>{inline(head)}{sub}</li>")
            parts.append(f"</{tag}>")
            out.append("".join(parts))
            continue
        para.append(s)
        i += 1
    flush()
    return title, toc, "\n".join(out)


def main():
    src, out_dir, img_dir = map(Path, sys.argv[1:4])
    title, toc, body = convert(src.read_text(encoding="utf-8"))
    body = body.replace('src="../images/', 'src="images/')
    toc_html = "<nav class=\"toc\"><strong>目次</strong><ol>" + "".join(
        f'<li><a href="#{a}">{inline(t)}</a></li>' for a, t in toc) + "</ol></nav>"
    page = f"""<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(title)}</title>
<meta name="description" content="2021年の卒業論文（XAGベースの量子回路合成で補助量子ビットを減らす手法）を、5年後にLLMと再検証した記録です。">
<meta property="og:title" content="{html.escape(title)}">
<meta property="og:type" content="article">
<style>{CSS}</style>
</head>
<body>
<main>
<h1>{inline(title)}</h1>
<div class="meta">MaSuCcHI ・ <a href="https://github.com/MaSuCcHI/xag-mbu-reverify">GitHub リポジトリ</a></div>
{toc_html}
{body}
<footer>コードと元データ：<a href="https://github.com/MaSuCcHI/xag-mbu-reverify">github.com/MaSuCcHI/xag-mbu-reverify</a></footer>
</main>
</body>
</html>
"""
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "index.html").write_text(page, encoding="utf-8")
    dst = out_dir / "images"
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(img_dir, dst)


if __name__ == "__main__":
    main()
