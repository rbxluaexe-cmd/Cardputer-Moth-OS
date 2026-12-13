import { h } from "../lib/dom.ts";

export function mountPlaceholder(el: HTMLElement, title: string, phase: string, text: string) {
  el.append(
    h("section", { class: "card placeholder" },
      h("div", { class: "phase-tag" }, phase),
      h("h2", null, title),
      h("p", null, text),
      h("p", { class: "muted" }, "Nothing here works yet. This tab is a placeholder so you can see where it will live."),
    ),
  );
}

