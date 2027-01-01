#!/usr/bin/env python3
"""Writes docs/ForgeScript/EngineAPI.md: MageCap Bellows' scripting API as ForgeScript sees it.

docs/ScriptingAPI.md describes the API for Python and ForgeScript side by side. This page has only the
ForgeScript side, for a reader (or an AI assistant) who writes ForgeScript: every engine function,
phrase, event and type from Resources/forgescript-api.json, with ForgeScript's type names and
counting, the ForgeScript sections of ScriptingAPI.md, and its ForgeScript examples.

    python Tools/MakeForgeScriptApiDoc.py           write the page
    python Tools/MakeForgeScriptApiDoc.py --check   exit 1 if the page isn't up to date (a test runs this)

Run it after Resources/forgescript-api.json or docs/ScriptingAPI.md changes, and commit the page.
"""

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
API = ROOT / "Resources" / "forgescript-api.json"
SCRIPTING_API = ROOT / "docs" / "ScriptingAPI.md"
OUT = ROOT / "docs" / "ForgeScript" / "EngineAPI.md"


def type_alternatives(text):
    """Splits 'Vec4 | list[float] | None' at the top level, as the language server's TypeAlternatives does."""
    parts, depth, start = [], 0, 0
    for i, c in enumerate(text + "|"):
        if c == "[":
            depth += 1
        elif c == "]":
            depth -= 1
        elif c == "|" and depth == 0:
            part = text[start:i].strip()
            if part:
                parts.append(part)
            start = i + 1
    return parts


def forge_type(text):
    """ForgeScript's name for an API type, as hover shows it (the language server's ForgeTypeName)."""
    names = []
    for part in type_alternatives(text):
        if part in ("str", "Key", "MouseButton"):
            name = "text"
        elif part in ("float", "int"):
            name = "number"
        elif part == "bool":
            name = "yes/no"
        elif part == "None":
            name = "nothing"
        elif part in ("Vec2", "Vec3"):
            name = "vector"
        elif part == "Vec4":
            name = "color"
        elif part == "Quat" or part.startswith("tuple["):
            name = "list"
        elif part.startswith("list[") and part.endswith("]"):
            name = "list of " + forge_type(part[5:-1])
        elif part.startswith("dict"):
            name = "map"
        elif part == "Value":
            name = "value"
        else:
            name = part
        if name not in names:
            names.append(name)
    return " or ".join(names)


def forge_value(value):
    if value is None:
        return "nothing"
    if value is True:
        return "true"
    if value is False:
        return "false"
    if isinstance(value, str):
        return json.dumps(value)
    if isinstance(value, float) and value.is_integer():
        return str(int(value))
    return json.dumps(value)


def signature(name, params, returns=None):
    parts = []
    for param in params or []:
        text = param["name"]
        if param.get("type"):
            text += ": " + forge_type(param["type"])
        if "default" in param:
            default = param["default"]
            vector = any(t in ("Vec2", "Vec3") for t in type_alternatives(param.get("type", "")))
            if vector and isinstance(default, list) and all(isinstance(v, (int, float)) for v in default):
                # A vector's default the way ForgeScript writes one: vector(0, 1, 0).
                text += " = vector(%s)" % ", ".join(forge_value(float(v)) for v in default)
            elif isinstance(default, list) and all(isinstance(v, (int, float)) for v in default):
                text += " = [%s]" % ", ".join(forge_value(float(v)) for v in default)
            else:
                text += " = " + forge_value(default)
        parts.append(text)
    text = "%s(%s)" % (name, ", ".join(parts))
    if returns and returns != "None":
        text += " -> " + forge_type(returns)
    return text


def forge_text(doc):
    """A doc string in ForgeScript's words: nothing, true and false."""
    doc = re.sub(r"\bNone\b", "nothing", doc)
    doc = re.sub(r"\bTrue\b", "true", doc)
    doc = re.sub(r"\bFalse\b", "false", doc)
    return doc.strip()


def sentence(doc):
    doc = forge_text(doc)
    # A doc that began with True, False or None begins with the value, as code: `true` while ...
    doc = re.sub(r"^(true|false|nothing)\b", lambda m: "`%s`" % m.group(1), doc)
    if doc and doc[-1] not in ".!?":
        doc += "."
    return doc


def sections(markdown):
    """(heading, level, body) for each heading of a Markdown file, code blocks kept whole."""
    result, heading, level, body, fence = [], "", 0, [], False
    for line in markdown.splitlines():
        if line.startswith("```"):
            fence = not fence
        match = None if fence else re.match(r"^(#{1,4}) (.*)$", line)
        if match:
            result.append((heading, level, "\n".join(body)))
            heading, level, body = match.group(2), len(match.group(1)), []
        else:
            body.append(line)
    result.append((heading, level, "\n".join(body)))
    return result


def forge_examples(body):
    """The ForgeScript examples in a section: each ```forge block, with the line that leads into it."""
    examples = []
    lines = body.splitlines()
    i = 0
    while i < len(lines):
        if lines[i].strip() == "```forge":
            j = i + 1
            while j < len(lines) and not lines[j].startswith("```"):
                j += 1
            examples.append((example_lead(lines, i), "\n".join(lines[i:j + 1])))
            i = j + 1
        else:
            i += 1
    return examples


def example_lead(lines, fence):
    """The sentence that leads into the example at lines[fence]: the paragraph just above it, when it's
    prose that ends with ':' and says nothing about Python. Anything else (a table row, a list, a label,
    another example) leads into nothing, so no sentence is cut in half."""
    k = fence - 1
    while k >= 0 and not lines[k].strip():
        k -= 1
    paragraph = []
    while k >= 0 and lines[k].strip() and not lines[k].startswith("```"):
        paragraph.insert(0, lines[k].strip())
        k -= 1
    text = " ".join(paragraph)
    if not text or text in ("ForgeScript:", "Python:") or not text.endswith(":") or text[0] in "|-*#>" or \
            re.match(r"^\d+\.", text) or re.search(r"\bPython\b|ValueError|TypeError|bellows\.", text):
        return ""
    return local_links(forge_text(text))


def local_links(text):
    """Links of text copied from docs/ScriptingAPI.md, made right from docs/ForgeScript."""
    def fix(match):
        label, target = match.group(1), match.group(2)
        if re.match(r"^[a-z]+:", target):
            return match.group(0)
        if target.startswith("#"):
            target = "../ScriptingAPI.md" + target
        elif target.startswith("ForgeScript/"):
            target = target[len("ForgeScript/"):]
        else:
            target = "../" + target
        return "[%s](%s)" % (label, target)
    return re.sub(r"\[([^\]]*)\]\(([^)\s]+)\)", fix, text)


def forge_code(code):
    """A Python line from the phrase table in ForgeScript: 'x.visible = True' is 'set x.visible to true'."""
    code = forge_text(code)
    match = re.match(r"^([A-Za-z_][\w.]*) = (.+)$", code)
    if match:
        code = "set %s to %s" % (match.group(1), match.group(2))
    return code


def forge_phrase_table(text):
    """In a '| Phrase | Same as |' table, the 'Same as' code written the ForgeScript way."""
    lines, in_table = text.splitlines(), False
    for i, line in enumerate(lines):
        if re.match(r"^\s*\| Phrase \| Same as \|", line):
            in_table = True
            continue
        if in_table and not line.strip().startswith("|"):
            in_table = False
        if in_table:
            lines[i] = re.sub(r"`([^`]*)`", lambda m: "`%s`" % forge_code(m.group(1)), line)
    return "\n".join(lines)


def forgescript_sections(markdown):
    """ScriptingAPI.md's 'Using the API from ForgeScript' section, without its Python column."""
    out, keep = [], False
    for heading, level, body in sections(markdown):
        if level == 2:
            keep = heading == "Using the API from ForgeScript"
        if not keep:
            continue
        text = body
        # The events table names each Python callback first: ForgeScript readers need only the event.
        text, tables = re.subn(r"^\| Python callback \| ForgeScript event \| When \|\n\|[-| ]+\|\n((?:\|.*\|\n?)+)",
                               lambda m: "| ForgeScript event | When |\n|---|---|\n" +
                               "".join("|" + "|".join(row.split("|")[2:]) + "\n" for row in m.group(1).splitlines()),
                               text + "\n", flags=re.M)
        if heading == "ForgeScript entity scripts" and tables != 1:
            sys.exit("MakeForgeScriptApiDoc: ScriptingAPI.md's events table changed; update the generator.")
        text = forge_phrase_table(text)
        # Said of the whole reference, where Python has its own parts; here there are only ForgeScript's.
        intro = ("Every function, class and property on this page that is not marked Python-only is also available\n"
                 "to [ForgeScript](ForgeScript/LanguageGuide.md), with the same names:")
        if heading == "Using the API from ForgeScript" and intro not in text:
            sys.exit("MakeForgeScriptApiDoc: ScriptingAPI.md's ForgeScript introduction changed; update the generator.")
        text = text.replace("Every function, class and property on this page that is not marked Python-only is also available\n"
                            "to [ForgeScript](ForgeScript/LanguageGuide.md), with the same names:",
                            "Every function, type and property below is available to [ForgeScript](ForgeScript/LanguageGuide.md), with the\n"
                            "same names as in the Scripting API reference:")
        text = local_links(text)
        out.append(("#" * (level + 1)) + " " + heading + "\n" + text.rstrip() + "\n")
    return "\n".join(out)


def build():
    api = json.loads(API.read_text(encoding="utf-8"))
    scripting = SCRIPTING_API.read_text(encoding="utf-8")
    all_sections = sections(scripting)

    examples_by_type = {}
    other_examples = []
    type_names = {t["name"] for t in api["types"]}
    for heading, _level, body in all_sections:
        found = forge_examples(body)
        if not found:
            continue
        name = heading.strip("` ")
        if name in type_names:
            examples_by_type.setdefault(name, []).extend(found)
        elif heading not in ("Using the API from ForgeScript", "ForgeScript entity scripts"):
            other_examples.append((heading, found))

    out = []
    out.append("# MageCap Bellows API for ForgeScript\n")
    out.append("Everything MageCap Bellows gives ForgeScript scripts: its functions, English phrases, events and "
               "types, with ForgeScript's type names and counting. It holds the same API as the "
               "[Scripting API reference](../ScriptingAPI.md), without the Python examples, so it's the one to read (or "
               "to give an AI assistant, with [ForAI.md](ForAI.md)) when you write ForgeScript. The full reference "
               "has more explanation for some features.\n")
    out.append("This page is made by `Tools/MakeForgeScriptApiDoc.py` from `Resources/forgescript-api.json` and "
               "the ForgeScript parts of `docs/ScriptingAPI.md`; a test checks it's up to date. Don't edit it by hand.\n")
    out.append("Types read the way ForgeScript says them: `text`, `number`, `yes/no` (true or false), `vector`, "
               "`color` (`[r, g, b, a]`, 0 to 1), `list of ...`, `nothing`. `value` is any of them. In a signature, "
               "`name: type` says what a value should be, `= x` is the value used when a call leaves it out, and "
               "`-> type` is what the function gives back; a call writes only the values, in order or by name: "
               "`raycast(my position, vector(0, -1, 0), ignore: self)`. Numbered things count from 1. In a phrase's "
               "pattern, a word in brackets stands for a value, written without the brackets: the pattern "
               "`show (widget)` is written `show pause_menu`.\n")

    out.append("## Contents\n")
    out.append("- [Scripts and the engine](#scripts-and-the-engine)\n- [Functions](#functions)\n- [Phrases](#phrases)\n"
               "- [Events](#events)\n- [Types](#types)\n- [More examples](#more-examples)\n")

    out.append("## Scripts and the engine\n")
    out.append(forgescript_sections(scripting))

    out.append("## Functions\n")
    out.append("Called by name from any script: `set hero to find_entity(\"Hero\")`.\n")
    for function in sorted(api["functions"], key=lambda f: f["name"]):
        line = "- `%s`" % signature(function["name"], function.get("params"), function.get("returns"))
        if function.get("doc"):
            line += ": " + sentence(function["doc"])
        out.append(line)
    out.append("")

    out.append("## Phrases\n")
    out.append("English lines that call the engine. A word in brackets is a value; write it without the brackets: "
               "`play animation \"Run\" on hero`.\n")
    for phrase in api["phrases"]:
        line = "- `%s`" % phrase["pattern"]
        if phrase.get("doc"):
            line += ": " + sentence(phrase["doc"])
        out.append(line)
    out.append("")

    out.append("## Events\n")
    out.append("The engine sends these; a script hears one with `when`, and the names after `with` receive its "
               "values in order: `when collided with other`.\n")
    for event in sorted(api["events"], key=lambda e: e["name"]):
        values = ", ".join("%s (%s)" % (v["name"], forge_type(v.get("type", "Value"))) for v in event.get("values", []))
        line = "- `when %s`" % event["name"]
        if values:
            line += " with " + values
        if event.get("doc"):
            line += ": " + sentence(event["doc"])
        out.append(line)
    out.append("")
    if api.get("event_files"):
        out.append("Events a project names in its files reach scripts too:\n")
        for files in api["event_files"]:
            values = ", ".join(v["name"] for v in files.get("values", []))
            out.append("- %s (`%s` files), with %s." % (forge_text(files.get("doc", "")).capitalize(), files["extension"], values))
        out.append("")

    out.append("## Types\n")
    for kind in sorted(api["types"], key=lambda t: t["name"]):
        out.append("### `%s`\n" % kind["name"])
        if kind.get("doc"):
            out.append(sentence(kind["doc"]) + "\n")
        constructor = kind.get("constructor")
        if constructor and constructor.get("params") is not None:
            out.append("Made with `%s`.\n" % signature(kind["name"], constructor.get("params")))
        rows = []
        for member in kind.get("members", []):
            if member["kind"] == "property":
                text = "`%s`: %s" % (member["name"], forge_type(member.get("type", "Value")))
                if member.get("readonly"):
                    text += ", read-only"
            else:
                name = member["name"] if member["kind"] == "method" else kind["name"] + "." + member["name"]
                text = "`%s`" % signature(name, member.get("params"), member.get("returns"))
            if member.get("doc"):
                text += ". " + sentence(member["doc"])
            elif not text.endswith("."):
                text += "."
            rows.append("- " + text)
        if rows:
            out.append("\n".join(rows) + "\n")
        for lead, code in examples_by_type.get(kind["name"], []):
            if lead:
                out.append(lead + "\n")
            out.append(code + "\n")

    out.append("## More examples\n")
    out.append("The Scripting API reference's other ForgeScript examples, under the section each comes from.\n")
    for heading, found in other_examples:
        out.append("### %s\n" % heading)
        for lead, code in found:
            if lead:
                out.append(lead + "\n")
            out.append(code + "\n")

    text = "\n".join(out)
    text = re.sub(r"\n{3,}", "\n\n", text).rstrip() + "\n"
    return text


def main():
    text = build()
    if "--check" in sys.argv[1:]:
        current = OUT.read_text(encoding="utf-8") if OUT.exists() else ""
        if current != text:
            print("docs/ForgeScript/EngineAPI.md is out of date: run python Tools/MakeForgeScriptApiDoc.py and commit it.")
            return 1
        print("ENGINE API DOC UP TO DATE")
        return 0
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print("Wrote docs/ForgeScript/EngineAPI.md (%d KB)." % (len(text.encode("utf-8")) // 1024))
    return 0


if __name__ == "__main__":
    sys.exit(main())
