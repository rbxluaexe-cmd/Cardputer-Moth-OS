// The API reference panel: docs/GAME_API.md (or docs/MICROBIT.md for a micro:bit project) rendered; the files are
// bundled as text: one source of truth.
import apiMd from "../../../docs/GAME_API.md?raw";
import microbitMd from "../../../docs/MICROBIT.md?raw";
import scratchMd from "../../../docs/SCRATCH.md?raw";
import { h } from "../lib/dom.ts";
import { inlineParts, parseMarkdown } from "./markdown.ts";

function inline(text: string): Array<Node | string> {
  return inlineParts(text).map((p) => (p.kind === "code" ? h("code", null, p.text) : p.kind === "bold" ? h("strong", null, p.text) : p.text));
}

export function renderDocs(which: "game" | "microbit" | "scratch" = "game"): HTMLElement {
  const root = h("div", { class: "g-docs" });
  for (const b of parseMarkdown(which === "microbit" ? microbitMd : which === "scratch" ? scratchMd : apiMd)) {
    if (b.t === "h") root.append(h(`h${Math.min(b.level + 1, 4)}` as "h2", null, ...inline(b.text)));
    else if (b.t === "p") root.append(h("p", null, ...inline(b.text)));
    else if (b.t === "quote") root.append(h("div", { class: "g-docs-draft" }, ...inline(b.text)));
    else if (b.t === "code") root.append(h("pre", null, h("code", null, b.text)));
    else if (b.t === "ul") root.append(h("ul", null, ...b.items.map((i) => h("li", null, ...inline(i)))));
    else root.append(h("table", null, h("thead", null, h("tr", null, ...b.head.map((c) => h("th", null, ...inline(c))))), h("tbody", null, ...b.rows.map((r) => h("tr", null, ...r.map((c) => h("td", null, ...inline(c))))))));
  }
  return root;
}
