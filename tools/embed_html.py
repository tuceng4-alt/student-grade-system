#!/usr/bin/env python3
"""把 web/index.html 转成 C 源文件 src/web_page.c（修改网页后运行一次即可）。

生成的文件只是一个字符串常量，主程序编译时不需要 Python。
"""
import pathlib

root = pathlib.Path(__file__).resolve().parent.parent
html = (root / "web" / "index.html").read_text(encoding="utf-8")
data = html.encode("utf-8")

lines = []
for line in html.splitlines(keepends=True):
    out = []
    for ch in line:
        if ch == "\\": out.append("\\\\")
        elif ch == '"': out.append('\\"')
        elif ch == "\n": out.append("\\n")
        elif ch == "\r": continue
        elif ch == "?": out.append("\\?")  # 避免被当成三字符组
        else: out.append(ch)
    lines.append('    "' + "".join(out) + '",')

src = ("/*\n * web_page.c —— 网页界面（由 tools/embed_html.py 从 web/index.html 自动生成，请勿手改）\n */\n"
       "/* 按行拆成多个字符串，避免单个字符串常量超出 C 标准与 MSVC 的长度限制 */\n"
       "const char *const WEB_PAGE_PARTS[] = {\n" + "\n".join(lines) + "\n    0\n};\n")
(root / "src" / "web_page.c").write_text(src, encoding="utf-8")
print(f"已生成 src/web_page.c（{len(data)} 字节）")
