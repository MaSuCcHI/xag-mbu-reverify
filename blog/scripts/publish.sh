#!/usr/bin/env bash
# Build both languages into site/ and copy them into the blog repo (blog.kmidel.com).
# Usage: blog/scripts/publish.sh [blog_repo_dir]   (default: ~/blog)
set -euo pipefail
cd "$(dirname "$0")/../.."
blog=${1:-$HOME/blog}
rm -rf site
python3 blog/scripts/build_html.py blog/en/article.md site blog/images en
python3 blog/scripts/build_html.py blog/ja/article.md site/ja blog/images ja
"$blog/scripts/sync_post.sh" "$PWD/site" xag-mbu-reverify
