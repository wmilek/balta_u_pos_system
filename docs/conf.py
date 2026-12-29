# SPDX-License-Identifier: Apache-2.0
#
# Sphinx configuration of the documentation site. Pages are Markdown (MyST),
# as in baltaDB's documentation. Build it with
#
#     pip install -r docs/requirements.txt
#     sphinx-build -W -b html docs docs/_build/html

project = "Balta µPOS"
author = "Balta µPOS contributors"
copyright = "2026, Balta µPOS contributors"

extensions = ["myst_parser", "sphinx_copybutton"]

myst_enable_extensions = ["colon_fence", "attrs_inline", "deflist"]
myst_heading_anchors = 3

# Unlabelled code blocks are layouts and diagrams, not Python.
highlight_language = "none"

exclude_patterns = ["_build", "tools", "Thumbs.db", ".DS_Store"]

html_theme = "furo"
html_title = "Balta µPOS"
html_static_path = ["_static"]
# Copied to the root of the site as they are: Google's proof of ownership.
html_extra_path = ["_extra"]
html_logo = "_static/logo.svg"
html_favicon = "_static/logo.svg"
html_css_files = ["pos.css"]
html_baseurl = "https://wmilek.github.io/balta_u_pos_system/"
html_show_sphinx = False
html_copy_source = False
html_show_sourcelink = False

_teal_light, _teal_dark = "#0c7a6d", "#3ddbc0"
html_theme_options = {
    "sidebar_hide_name": False,
    "source_repository": "https://github.com/wmilek/balta_u_pos_system/",
    "source_branch": "main",
    "source_directory": "docs/",
    "top_of_page_buttons": [],
    "light_css_variables": {
        "color-brand-primary": _teal_light,
        "color-brand-content": _teal_light,
        "color-brand-visited": _teal_light,
    },
    "dark_css_variables": {
        "color-brand-primary": _teal_dark,
        "color-brand-content": _teal_dark,
        "color-brand-visited": _teal_dark,
    },
    "footer_icons": [
        {
            "name": "GitHub",
            "url": "https://github.com/wmilek/balta_u_pos_system",
            "html": '<svg stroke="currentColor" fill="currentColor" '
                    'stroke-width="0" viewBox="0 0 16 16"><path '
                    'fill-rule="evenodd" d="M8 0C3.58 0 0 3.58 0 8c0 3.54 '
                    '2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-'
                    '.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82'
                    '-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72'
                    ' 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-'
                    '3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-'
                    '1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27'
                    '.68 0 1.36.09 2 .27 1.53-1.04 2.2-.82 2.2-.82.44 1.1'
                    '.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 '
                    '3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-'
                    '.01 2.2 0 .21.15.46.55.38A8.013 8.013 0 0 0 16 8c0-'
                    '4.42-3.58-8-8-8z"></path></svg>',
            "class": "",
        },
    ],
}


def write_sitemap(app, exception):
    """Write sitemap.xml, for search engines, at the root of the site."""
    if exception is not None or app.builder.name != "html":
        return
    import os
    from xml.sax.saxutils import escape

    urls = []
    for doc in sorted(app.env.found_docs):
        page = app.builder.get_target_uri(doc)
        if page == "index.html":
            page = ""
        elif page.endswith("/index.html"):
            page = page[: -len("index.html")]
        urls.append(html_baseurl + page)
    with open(os.path.join(app.outdir, "sitemap.xml"), "w", encoding="utf-8") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n')
        f.write('<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n')
        for url in urls:
            f.write("  <url><loc>%s</loc></url>\n" % escape(url))
        f.write("</urlset>\n")


def setup(app):
    app.connect("build-finished", write_sitemap)
