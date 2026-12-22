#!/usr/bin/env python3
"""Build the article Markdown into a standalone HTML page for GitHub Pages.

Dependency-free: handles the subset of Markdown used in the article
(headings, paragraphs, lists, tables, fenced code, images, links,
bold, inline code, raw HTML lines such as <details>).

Usage: python3 build_html.py <article.md> <out_dir> <images_dir> [ja|en]
"""
import html
import re
import shutil
import sys
from pathlib import Path

CSS = """
:root {
  --fg:#1f2328; --muted:#6a737d; --bg:#fbfaf7; --card:#ffffff; --line:#e6e2da;
  --code:#f3f1ec; --accent:#3b5bdb; --accent-soft:#e8ecfd; --link:#2f4fc7;
  --shadow:0 1px 2px rgba(0,0,0,.04),0 6px 24px rgba(0,0,0,.06);
}
* { box-sizing:border-box; }
html { scroll-behavior:smooth; scroll-padding-top:24px; }
body { margin:0; background:var(--bg); color:var(--fg);
  font-family:"Hiragino Sans","Hiragino Kaku Gothic ProN","Noto Sans JP","Yu Gothic UI",Meiryo,system-ui,sans-serif;
  line-height:1.9; font-size:16.5px; letter-spacing:.02em; -webkit-font-smoothing:antialiased; }
#progress { position:fixed; top:0; left:0; height:3px; width:0; background:var(--accent); z-index:10; transition:width .1s; }

.hero { padding:88px 24px 56px; text-align:center; border-bottom:1px solid var(--line);
  background:radial-gradient(1200px 400px at 50% -100px, var(--accent-soft), transparent); }
.hero .eyebrow { display:inline-block; font-size:.78em; letter-spacing:.12em; color:var(--accent);
  border:1px solid var(--accent); border-radius:999px; padding:2px 12px; margin-bottom:20px; }
.hero h1 { font-size:clamp(1.7em,4.2vw,2.6em); line-height:1.35; margin:0 auto 16px; max-width:820px; font-weight:800; }
.hero .lead { color:var(--muted); max-width:640px; margin:0 auto 24px; font-size:.98em; }
.hero .meta { display:flex; gap:18px; justify-content:center; flex-wrap:wrap; color:var(--muted); font-size:.86em; }
.hero .meta a { color:inherit; }

.layout { display:grid; grid-template-columns:minmax(0,1fr); max-width:1180px; margin:0 auto; padding:0 20px; gap:56px; }
@media (min-width:1100px) { .layout { grid-template-columns:240px minmax(0,760px); justify-content:center; } }
article { padding:40px 0 96px; min-width:0; }

nav.toc { font-size:.86em; line-height:1.6; }
nav.toc .ttl { font-weight:700; letter-spacing:.1em; color:var(--muted); font-size:.82em; margin-bottom:10px; }
nav.toc ol { list-style:none; margin:0; padding:0; counter-reset:t; }
nav.toc li { counter-increment:t; margin:0; }
nav.toc a { display:block; padding:6px 10px 6px 12px; color:var(--muted); text-decoration:none;
  border-left:2px solid var(--line); }
nav.toc a::before { content:counter(t) ". "; opacity:.6; }
nav.toc a:hover { color:var(--fg); }
nav.toc a.active { color:var(--accent); border-left-color:var(--accent); font-weight:600; }
@media (min-width:1100px) { nav.toc { position:sticky; top:32px; align-self:start; margin-top:48px;
  max-height:calc(100vh - 64px); overflow:auto; } }
@media (max-width:1099px) { nav.toc { background:var(--card); border:1px solid var(--line); border-radius:12px;
  padding:16px 18px; margin-top:32px; box-shadow:var(--shadow); } }

article { counter-reset:h2; }
h2 { counter-increment:h2; font-size:1.5em; line-height:1.45; margin:72px 0 20px; font-weight:800;
  display:flex; gap:12px; align-items:baseline; }
h2::before { content:counter(h2, decimal-leading-zero); font-size:.62em; color:var(--accent);
  background:var(--accent-soft); border-radius:6px; padding:2px 8px; flex:none; transform:translateY(-3px); }
h3 { font-size:1.15em; margin:44px 0 12px; padding-left:12px; border-left:4px solid var(--accent); line-height:1.5; }
p, ul, ol, pre, details, figure, .table { margin:0 0 22px; }
ul, ol { padding-left:1.4em; } li { margin:6px 0; } li::marker { color:var(--accent); }
a { color:var(--link); text-decoration-thickness:1px; text-underline-offset:3px; }
strong { background:linear-gradient(transparent 62%, var(--accent-soft) 62%); }

code { font-family:"JetBrains Mono",SFMono-Regular,Consolas,"Liberation Mono",monospace; font-size:.86em;
  background:var(--code); padding:2px 6px; border-radius:5px; }
pre { background:#1e2128; color:#e6e8ee; padding:16px 18px; border-radius:12px; overflow-x:auto; line-height:1.6;
  box-shadow:var(--shadow); }
pre code { background:none; padding:0; color:inherit; font-size:.84em; }
pre code.language-text { white-space:pre; }

.table { overflow-x:auto; border:1px solid var(--line); border-radius:12px; background:var(--card); box-shadow:var(--shadow); }
table { border-collapse:collapse; width:100%; font-size:.9em; line-height:1.65; }
th, td { padding:10px 14px; text-align:left; vertical-align:top; border-bottom:1px solid var(--line); }
th { background:var(--code); font-weight:700; white-space:nowrap; }
tbody tr:last-child td { border-bottom:none; }
tbody tr:hover td { background:var(--accent-soft); }

figure { background:var(--card); border:1px solid var(--line); border-radius:14px; padding:20px; text-align:center;
  box-shadow:var(--shadow); }
figure img { max-width:100%; height:auto; border-radius:6px; cursor:zoom-in; }
figcaption { color:var(--muted); font-size:.84em; margin-top:10px; }
.zoom { position:fixed; inset:0; background:rgba(0,0,0,.8); display:none; align-items:center; justify-content:center;
  z-index:20; cursor:zoom-out; padding:24px; }
.zoom.on { display:flex; } .zoom img { max-width:100%; max-height:100%; background:#fff; border-radius:8px; padding:12px; }

details { background:var(--card); border:1px solid var(--line); border-radius:12px; padding:14px 20px; box-shadow:var(--shadow); }
summary { cursor:pointer; font-weight:700; color:var(--accent); list-style:none; }
summary::-webkit-details-marker { display:none; }
summary::before { content:"▸"; display:inline-block; margin-right:8px; transition:transform .2s; }
details[open] summary::before { transform:rotate(90deg); }
details[open] summary { margin-bottom:14px; }

footer { border-top:1px solid var(--line); color:var(--muted); font-size:.86em; text-align:center; padding:32px 20px 48px; }
#top { position:fixed; right:20px; bottom:20px; width:44px; height:44px; border-radius:50%; border:1px solid var(--line);
  background:var(--card); color:var(--fg); box-shadow:var(--shadow); font-size:18px; cursor:pointer;
  opacity:0; pointer-events:none; transition:opacity .2s; }
#top.on { opacity:1; pointer-events:auto; }
"""


LABELS = {
    "ja": dict(cpm=600, toc="目次", read="約{}分で読めます", top="ページの先頭へ",
               foot="コードと元データ：", other="English", other_href="../",
               desc="2021年の卒業論文（XAGベースの量子回路合成で補助量子ビットを減らす手法）を、5年後にLLMと再検証した記録です。"),
    "en": dict(cpm=1100, toc="CONTENTS", read="{} min read", top="Back to top",
               foot="Code and raw data: ", other="日本語", other_href="ja/",
               desc="Re-checking my 2021 undergrad thesis on cutting ancilla qubits in XAG-based quantum circuit synthesis, five years later, with help from an AI (a large language model)."),
}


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
            out.append('<div class="table">' + "\n".join(t) + "</tbody></table></div>")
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
    lang = sys.argv[4] if len(sys.argv) > 4 else "ja"
    L = LABELS[lang]
    title, toc, body = convert(src.read_text(encoding="utf-8"))
    body = body.replace('src="../images/', 'src="images/')
    chars = len(re.sub(r"<[^>]+>", "", body))
    minutes = max(1, round(chars / L["cpm"]))
    toc_html = '<nav class="toc"><div class="ttl">{L["toc"]}</div><ol>' + "".join(
        f'<li><a href="#{a}">{inline(t)}</a></li>' for a, t in toc) + "</ol></nav>"
    desc = L["desc"]
    page = f"""<!DOCTYPE html>
<html lang="{lang}">
<head>
<meta charset="utf-8">
<script>window.dataLayer=window.dataLayer||[];window.dataLayer.push({{'gtm.start':new Date().getTime(),event:'gtm.js'}});function gtag(){{dataLayer.push(arguments);}}gtag('js',new Date());</script>
<script async src="https://www.googletagmanager.com/gtm.js?id=GTM-PF855PN4"></script>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(title)}</title>
<meta name="description" content="{desc}">
<meta property="og:title" content="{html.escape(title)}">
<meta property="og:description" content="{desc}">
<meta property="og:type" content="article">
<meta name="theme-color" content="#3b5bdb">
<meta name="color-scheme" content="light">
<style>{CSS}</style>
</head>
<body>
<div id="progress"></div>
<header class="hero">
  <div class="eyebrow">QUANTUM CIRCUIT SYNTHESIS</div>
  <h1>{inline(title)}</h1>
  <p class="lead">{desc}</p>
  <div class="meta"><span>MaSuCcHI</span><span>{L["read"].format(minutes)}</span>
    <a href="https://github.com/MaSuCcHI/xag-mbu-reverify">GitHub</a><a href="{L["other_href"]}">{L["other"]}</a></div>
</header>
<div class="layout">
{toc_html}
<article>
{body}
</article>
</div>
<footer>{L["foot"]}<a href="https://github.com/MaSuCcHI/xag-mbu-reverify">github.com/MaSuCcHI/xag-mbu-reverify</a></footer>
<button id="top" aria-label="{L["top"]}">↑</button>
<div class="zoom" id="zoom"><img alt=""></div>
<script>
(() => {{
  const bar = document.getElementById("progress"), top = document.getElementById("top");
  const onScroll = () => {{
    const h = document.documentElement, max = h.scrollHeight - h.clientHeight;
    bar.style.width = (max > 0 ? h.scrollTop / max * 100 : 0) + "%";
    top.classList.toggle("on", h.scrollTop > 600);
  }};
  addEventListener("scroll", onScroll, {{ passive: true }}); onScroll();
  top.onclick = () => scrollTo({{ top: 0 }});
  const links = [...document.querySelectorAll("nav.toc a")];
  const io = new IntersectionObserver(es => es.forEach(e => {{
    if (!e.isIntersecting) return;
    links.forEach(a => a.classList.toggle("active", a.hash === "#" + e.target.id));
  }}), {{ rootMargin: "0px 0px -75% 0px" }});
  document.querySelectorAll("article h2").forEach(h => io.observe(h));
  const z = document.getElementById("zoom"), zi = z.querySelector("img");
  document.querySelectorAll("figure img").forEach(i => i.onclick = () => {{ zi.src = i.src; z.classList.add("on"); }});
  z.onclick = () => z.classList.remove("on");
  addEventListener("keydown", e => {{ if (e.key === "Escape") z.classList.remove("on"); }});
}})();
</script>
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
