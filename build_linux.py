#!/usr/bin/env python3
"""Build a Linux/Linda-compatible .nvda-addon package without requiring scons."""

import gettext
import os
import shutil
import subprocess
import sys
import zipfile

REPO_ROOT = os.path.dirname(os.path.abspath(__file__))
ADDON_DIR = os.path.join(REPO_ROOT, "addon")

sys.path.insert(0, REPO_ROOT)
import buildVars  # noqa: E402


def compile_translations():
    locale_dir = os.path.join(ADDON_DIR, "locale")
    if not os.path.isdir(locale_dir):
        return
    msgfmt = shutil.which("msgfmt")
    if not msgfmt:
        print("Warning: msgfmt not found; skipping .po compilation.", file=sys.stderr)
        return
    for lang in sorted(os.listdir(locale_dir)):
        po_path = os.path.join(locale_dir, lang, "LC_MESSAGES", "nvda.po")
        mo_path = os.path.join(locale_dir, lang, "LC_MESSAGES", "nvda.mo")
        if os.path.isfile(po_path):
            subprocess.run([msgfmt, "-o", mo_path, po_path], check=True)


def generate_manifest():
    tpl_path = os.path.join(REPO_ROOT, "manifest.ini.tpl")
    out_path = os.path.join(ADDON_DIR, "manifest.ini")
    with open(tpl_path, "r", encoding="utf-8") as f:
        tpl = f.read()
    manifest = tpl.format(**buildVars.addon_info)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write(manifest)


def generate_translated_manifests():
    tpl_path = os.path.join(REPO_ROOT, "manifest-translated.ini.tpl")
    locale_dir = os.path.join(ADDON_DIR, "locale")
    with open(tpl_path, "r", encoding="utf-8") as f:
        tpl = f.read()
    for lang in sorted(os.listdir(locale_dir)):
        lang_dir = os.path.join(locale_dir, lang)
        mo_path = os.path.join(lang_dir, "LC_MESSAGES", "nvda.mo")
        if not os.path.isfile(mo_path):
            continue
        tr = gettext.translation("nvda", localedir=locale_dir, languages=[lang])
        _ = tr.gettext
        rendered = tpl.format(
            addon_summary=_(buildVars.addon_info["addon_summary"]),
            addon_description=_(buildVars.addon_info["addon_description"]),
        )
        with open(os.path.join(lang_dir, "manifest.ini"), "w", encoding="utf-8") as f:
            f.write(rendered)


def build_docs():
    try:
        import markdown
    except ImportError:
        print("Warning: python 'markdown' package not found; skipping HTML docs.", file=sys.stderr)
        return

    doc_dir = os.path.join(ADDON_DIR, "doc")
    os.makedirs(doc_dir, exist_ok=True)
    style_src = os.path.join(REPO_ROOT, "style.css")
    if os.path.isfile(style_src):
        shutil.copy2(style_src, os.path.join(doc_dir, "style.css"))
    readme_src = os.path.join(REPO_ROOT, "README.md")
    base_doc_dir = os.path.join(doc_dir, buildVars.baseLanguage)
    os.makedirs(base_doc_dir, exist_ok=True)
    if os.path.isfile(readme_src):
        shutil.copy2(readme_src, os.path.join(base_doc_dir, "readme.md"))

    locale_dir = os.path.join(ADDON_DIR, "locale")
    header_dic = {'[[!meta title="': "# ", '"]]': " #"}
    for lang in sorted(os.listdir(doc_dir)):
        lang_doc_dir = os.path.join(doc_dir, lang)
        if not os.path.isdir(lang_doc_dir):
            continue
        try:
            _ = gettext.translation("nvda", localedir=locale_dir, languages=[lang]).gettext
            summary = _(buildVars.addon_info["addon_summary"])
        except Exception:
            summary = buildVars.addon_info["addon_summary"]
        title = f"{summary} {buildVars.addon_info['addon_version']}"
        html_lang = lang.replace("_", "-")
        for fname in sorted(os.listdir(lang_doc_dir)):
            if not fname.endswith(".md"):
                continue
            src = os.path.join(lang_doc_dir, fname)
            dst = os.path.join(lang_doc_dir, fname[:-3] + ".html")
            with open(src, "r", encoding="utf-8") as f:
                md_text = f.read()
            for k, v in header_dic.items():
                md_text = md_text.replace(k, v, 1)
            html_body = markdown.markdown(md_text, extensions=buildVars.markdownExtensions)
            doc_text = "\n".join(
                [
                    "<!DOCTYPE html>",
                    f'<html lang="{html_lang}">',
                    "<head>",
                    '<meta charset="UTF-8">',
                    '<meta name="viewport" content="width=device-width, initial-scale=1.0">',
                    '<link rel="stylesheet" type="text/css" href="../style.css" media="screen">',
                    f"<title>{title}</title>",
                    "</head>\n<body>",
                    html_body,
                    "</body>\n</html>",
                ]
            )
            with open(dst, "w", encoding="utf-8") as f:
                f.write(doc_text)


def build_native_extension():
    script = os.path.join(REPO_ROOT, "IndentNavLineSplitter", "build_linux.sh")
    subprocess.run(["bash", script], check=True)


def create_bundle(dest_path):
    excluded = set(buildVars.excludedFiles)
    with zipfile.ZipFile(dest_path, "w", zipfile.ZIP_DEFLATED) as z:
        for dirpath, dirnames, filenames in os.walk(ADDON_DIR):
            dirnames[:] = [d for d in sorted(dirnames) if d != "__pycache__"]
            rel_dir = os.path.relpath(dirpath, ADDON_DIR)
            for filename in sorted(filenames):
                if filename.endswith((".pyd", ".pyc", ".pyo")):
                    continue
                rel_path = filename if rel_dir == "." else os.path.join(rel_dir, filename)
                if rel_path in excluded:
                    continue
                abs_path = os.path.join(dirpath, filename)
                z.write(abs_path, rel_path.replace(os.sep, "/"))


def main():
    build_native_extension()
    compile_translations()
    generate_manifest()
    generate_translated_manifests()
    build_docs()
    out_name = f"{buildVars.addon_info['addon_name']}-{buildVars.addon_info['addon_version']}-linux.nvda-addon"
    out_path = os.path.join(REPO_ROOT, out_name)
    create_bundle(out_path)
    print(f"Created {out_path}")


if __name__ == "__main__":
    main()
