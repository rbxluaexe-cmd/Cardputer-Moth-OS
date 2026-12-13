import type { TransferQueue } from "./lib/queue.ts";
import type { DeviceApi, Hello } from "./types.ts";

export interface AppCtx {
  api: DeviceApi;
  queue: TransferQueue;
  /** True while a Cardputer is connected (hello() throws otherwise). */
  connected: () => boolean;
  hello: () => Hello;
  refreshHello: () => Promise<Hello>;
  /** Drops the session and shows the connect screen. */
  leave: (reason?: string) => void;
}
