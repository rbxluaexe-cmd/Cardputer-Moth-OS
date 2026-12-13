import { h } from "./dom.ts";

export interface ConfirmOpts {
  title: string;
  body: string | Node;
  ok: string;
  danger?: boolean;
  cancel?: string;
}

function overlay(content: HTMLElement, onEsc: () => void): { close: () => void } {
  const ov = h("div", { class: "overlay" }, content);
  const key = (e: KeyboardEvent) => {
    if (e.key === "Escape") onEsc();
  };
  document.addEventListener("keydown", key);
  document.body.appendChild(ov);
  return {
    close() {
      document.removeEventListener("keydown", key);
      ov.remove();
    },
  };
}

export function confirmDialog(o: ConfirmOpts): Promise<boolean> {
  return new Promise((resolve) => {
    let done = false;
    const finish = (v: boolean) => {
      if (done) return;
      done = true;
      ov.close();
      resolve(v);
    };
    const okBtn = h("button", { class: `btn ${o.danger ? "danger" : "primary"}`, onclick: () => finish(true) }, o.ok);
    const card = h(
      "div",
      { class: "dialog", role: "dialog", "aria-modal": "true" },
      h("h3", null, o.title),
      h("div", { class: "dialog-body" }, o.body),
      h("div", { class: "dialog-actions" }, h("button", { class: "btn", onclick: () => finish(false) }, o.cancel ?? "Cancel"), okBtn),
    );
    const ov = overlay(card, () => finish(false));
    okBtn.focus();
  });
}

export interface PromptOpts {
  title: string;
  label: string;
  value?: string;
  ok: string;
  /** Returns an error message to keep the dialog open, or null when fine. */
  validate?: (v: string) => string | null;
}

export function promptDialog(o: PromptOpts): Promise<string | null> {
  return new Promise((resolve) => {
    let done = false;
    const finish = (v: string | null) => {
      if (done) return;
      done = true;
      ov.close();
      resolve(v);
    };
    const input = h("input", { class: "input", type: "text", value: o.value ?? "", spellcheck: "false" });
    const msg = h("div", { class: "field-error" });
    const submit = () => {
      const v = input.value;
      const bad = o.validate?.(v) ?? null;
      if (bad) {
        msg.textContent = bad;
        return;
      }
      finish(v);
    };
    input.addEventListener("keydown", (e) => {
      if (e.key === "Enter") submit();
    });
    const card = h(
      "div",
      { class: "dialog", role: "dialog", "aria-modal": "true" },
      h("h3", null, o.title),
      h("label", { class: "field" }, h("span", null, o.label), input, msg),
      h("div", { class: "dialog-actions" }, h("button", { class: "btn", onclick: () => finish(null) }, "Cancel"), h("button", { class: "btn primary", onclick: submit }, o.ok)),
    );
    const ov = overlay(card, () => finish(null));
    input.focus();
    // select the name part, not the extension
    const dot = input.value.lastIndexOf(".");
    input.setSelectionRange(0, dot > 0 ? dot : input.value.length);
  });
}

let toastHost: HTMLElement | null = null;

export function toast(message: string, kind: "info" | "error" | "ok" = "info", ms = 4500) {
  if (!toastHost) {
    toastHost = h("div", { class: "toasts", "aria-live": "polite" });
    document.body.appendChild(toastHost);
  }
  const t = h("div", { class: `toast ${kind}` }, message);
  toastHost.appendChild(t);
  setTimeout(() => t.remove(), kind === "error" ? Math.max(ms, 7000) : ms);
}
