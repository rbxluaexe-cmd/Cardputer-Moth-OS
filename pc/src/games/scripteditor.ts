// CodeMirror 6 editor with Lua highlighting (Luau is a superset: the legacy lua mode colours it well enough).
import { defaultKeymap, history, historyKeymap, indentWithTab } from "@codemirror/commands";
import { StreamLanguage, bracketMatching, defaultHighlightStyle, indentOnInput, syntaxHighlighting } from "@codemirror/language";
import { lua } from "@codemirror/legacy-modes/mode/lua";
import { python } from "@codemirror/legacy-modes/mode/python";
import { lintGutter, setDiagnostics, type Diagnostic } from "@codemirror/lint";
import { Compartment, EditorState } from "@codemirror/state";
import { EditorView, drawSelection, highlightActiveLine, keymap, lineNumbers } from "@codemirror/view";

export interface ScriptEditor {
  getText(): string;
  setText(text: string): void;
  /** highlighting: Luau (default) or Python (micro:bit programs) */
  setLanguage(lang: "luau" | "python"): void;
  setIssues(issues: Array<{ line: number; message: string }>): void;
  goToLine(line: number): void;
  focus(): void;
  destroy(): void;
}

export function createScriptEditor(host: HTMLElement, initial: string, onChange: (text: string) => void): ScriptEditor {
  let silent = false;
  const language = new Compartment();
  const luau = StreamLanguage.define(lua);
  const py = StreamLanguage.define(python);
  const view = new EditorView({
    parent: host,
    state: EditorState.create({
      doc: initial,
      extensions: [
        lineNumbers(),
        lintGutter(),
        history(),
        drawSelection(),
        indentOnInput(),
        bracketMatching(),
        highlightActiveLine(),
        syntaxHighlighting(defaultHighlightStyle),
        language.of(luau),
        keymap.of([...defaultKeymap, ...historyKeymap, indentWithTab]),
        EditorView.updateListener.of((u) => {
          if (u.docChanged && !silent) onChange(u.state.doc.toString());
        }),
        EditorView.theme({ "&": { height: "100%", fontSize: "13px" }, ".cm-scroller": { fontFamily: "Consolas, 'Cascadia Mono', monospace" } }),
      ],
    }),
  });
  return {
    getText: () => view.state.doc.toString(),
    setText(text) {
      silent = true;
      view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: text }, selection: { anchor: 0 } });
      silent = false;
    },
    setLanguage(lang) {
      view.dispatch({ effects: language.reconfigure(lang === "python" ? py : luau) });
    },
    setIssues(issues) {
      const doc = view.state.doc;
      const diags: Diagnostic[] = issues.map((i) => {
        const ln = doc.line(Math.min(Math.max(i.line, 1), doc.lines));
        return { from: ln.from, to: Math.max(ln.to, ln.from), severity: "error", message: i.message };
      });
      view.dispatch(setDiagnostics(view.state, diags));
    },
    goToLine(line) {
      const ln = view.state.doc.line(Math.min(Math.max(line, 1), view.state.doc.lines));
      view.dispatch({ selection: { anchor: ln.from }, scrollIntoView: true });
      view.focus();
    },
    focus: () => view.focus(),
    destroy: () => view.destroy(),
  };
}
