#!/usr/bin/env python3
"""Copia data/event.json dentro de web/index.html (respaldo sin red). Uso: python3 web/embed_data.py"""
import json, pathlib, re
root = pathlib.Path(__file__).resolve().parent.parent
data = json.loads((root / "data" / "event.json").read_text(encoding="utf-8"))
blob = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
page = root / "web" / "index.html"
html = page.read_text(encoding="utf-8")
html, n = re.subn(r"/\*EVENT_JSON_START\*/.*?/\*EVENT_JSON_END\*/",
                  lambda m: "/*EVENT_JSON_START*/" + blob + "/*EVENT_JSON_END*/", html, flags=re.S)
assert n == 1, "marcador no encontrado"
page.write_text(html, encoding="utf-8")
print(f"OK: {len(blob)} bytes integrados en {page}")
