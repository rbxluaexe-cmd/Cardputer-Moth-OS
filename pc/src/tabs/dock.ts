import { clear, h, ICON, svgIcon } from "../lib/dom.ts";
import { formatBytes, formatEta, formatPercent, formatSpeed } from "../lib/format.ts";
import type { TransferQueue } from "../lib/queue.ts";

/** Bottom bar with every transfer: progress, speed, cancel. Hidden when empty. */
export function mountDock(el: HTMLElement, q: TransferQueue) {
  const render = () => {
    clear(el);
    el.classList.toggle("hidden", q.jobs.length === 0);
    if (!q.jobs.length) return;
    const finished = q.jobs.some((j) => !(j.state === "queued" || j.state === "running"));
    el.append(h("div", { class: "dock-head" }, h("strong", null, "Transfers"), finished ? h("button", { class: "link", onclick: () => q.clearFinished() }, "Clear finished") : null));
    for (const j of q.jobs.slice(-5)) {
      const pct = formatPercent(j.done, j.total);
      const status =
        j.state === "running" ? `${formatBytes(j.done)} of ${formatBytes(j.total)}  ${formatSpeed(j.bps)}  ${formatEta(j.done, j.total, j.bps)}`
        : j.state === "queued" ? "Waiting"
        : j.state === "done" ? "Done"
        : j.state === "cancelled" ? "Cancelled"
        : j.error ?? "Failed";
      el.append(
        h("div", { class: `job ${j.state}` },
          h("span", { class: "job-dir" }, svgIcon(j.kind === "put" ? ICON.upload : ICON.download)),
          h("span", { class: "job-name" }, j.name),
          h("div", { class: "meter" }, h("div", { class: "meter-fill", style: `width:${j.state === "done" ? 100 : pct}%` })),
          h("span", { class: "job-status" }, status),
          j.state === "running" || j.state === "queued" ? h("button", { class: "icon-btn", title: "Cancel", onclick: () => void q.cancel(j.id) }, svgIcon(ICON.x)) : h("span", { class: "icon-spacer" }),
        ),
      );
    }
  };
  q.onChange(render);
  render();
}
