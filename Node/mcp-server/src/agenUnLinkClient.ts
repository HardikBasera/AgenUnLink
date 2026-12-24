import net from "node:net";
import { randomUUID } from "node:crypto";
import { readFileSync } from "node:fs";
import { projectRoot } from "./memory.js";

export interface AgenUnLinkResponse {
  id: string;
  ok: boolean;
  data?: unknown;
  error?: string;
}

export const DEFAULT_PORT = 6578;

/** Port of the in-editor bridge: AGEN_UNLINK_PORT, else 6578. */
export function defaultPort(env: NodeJS.ProcessEnv = process.env): number {
  const raw = env.AGEN_UNLINK_PORT;
  if (typeof raw !== "string" || !/^[0-9]+$/.test(raw)) return DEFAULT_PORT;
  const n = Number.parseInt(raw, 10);
  return n >= 1 && n <= 65535 ? n : DEFAULT_PORT;
}

/**
 * Session token of the bridge: AGEN_UNLINK_TOKEN, else the content of the file AGEN_UNLINK_TOKEN_FILE names, else "".
 * The file is for CLIs that are configured on their command line, which other local programs can read. It is read
 * for every request, so a token the editor has replaced in it is picked up.
 */
function sessionToken(env: NodeJS.ProcessEnv = process.env): string {
  if (env.AGEN_UNLINK_TOKEN) return env.AGEN_UNLINK_TOKEN;
  if (!env.AGEN_UNLINK_TOKEN_FILE) return "";
  try {
    return readFileSync(env.AGEN_UNLINK_TOKEN_FILE, "utf8").trim();
  } catch {
    return ""; // the bridge answers "unauthorized", and the user gets the restart hint
  }
}

/**
 * The project this session belongs to; the editor refuses a request for another one. A configuration made for one
 * session (Claude, Codex, one written by hand) names it. Antigravity reads one file for all projects, which names the
 * project that was opened last: there the folder the program runs in decides.
 */
function requestProject(env: NodeJS.ProcessEnv = process.env): string {
  return env.AGEN_UNLINK_CLI !== "antigravity" && env.AGEN_UNLINK_PROJECT_ROOT ? env.AGEN_UNLINK_PROJECT_ROOT : projectRoot();
}

const CONNECT_BUDGET_MS = 10000;
const CONNECT_BACKOFFS_MS = [250, 500, 1000, 2000];

/**
 * Open a socket to the in-editor AgenUnLink, retrying transient CONNECT failures.
 *
 * The Unreal bridge listener can be briefly unavailable (editor start-up, restart) — a window in which
 * connect fails with ECONNREFUSED. A tool call that lands in that window should ride it out, not error: a
 * flaky-feeling tool trains the CLI to stop calling tools and ask the user / write scripts instead. We only
 * ever retry the CONNECT, never a request that was already written (see agenUnLinkRequest) — re-sending a
 * mutation like create_gameobject could execute it twice.
 */
function connectWithRetry(port: number, budgetMs = CONNECT_BUDGET_MS): Promise<net.Socket> {
  const start = Date.now();
  let attempt = 0;

  return new Promise((resolve, reject) => {
    const tryOnce = () => {
      const socket = net.createConnection({ host: "127.0.0.1", port });
      let done = false;

      const onConnect = () => {
        if (done) return;
        done = true;
        socket.removeListener("error", onError);
        resolve(socket);
      };

      const onError = (err: Error) => {
        if (done) return;
        done = true;
        socket.removeListener("connect", onConnect);
        socket.destroy();

        const elapsed = Date.now() - start;
        if (elapsed >= budgetMs) {
          reject(
            new Error(
              `Cannot reach the AgenUnLink on 127.0.0.1:${port} (${err.message}). Retried for ` +
                `${Math.round(budgetMs / 1000)}s — open your Unreal Editor project with the AgenUnLink plugin enabled, then try again.`,
            ),
          );
          return;
        }
        const backoff = CONNECT_BACKOFFS_MS[Math.min(attempt, CONNECT_BACKOFFS_MS.length - 1)];
        attempt++;
        setTimeout(tryOnce, Math.min(backoff, Math.max(0, budgetMs - elapsed)));
      };

      socket.once("connect", onConnect);
      socket.once("error", onError);
    };

    tryOnce();
  });
}

/**
 * Send one command to the in-editor AgenUnLink and await one response.
 *
 * Connect-per-request: opening a fresh socket each
 * call is the most resilient approach — there is no stale connection to recover. The response timer starts
 * only AFTER a connection is established, so a slow reconnect does not eat into the command's own timeout.
 */
export function agenUnLinkRequest(
  port: number,
  command: string,
  params: Record<string, unknown> = {},
  timeoutMs = 15000,
): Promise<unknown> {
  const id = randomUUID();

  return connectWithRetry(port).then(
    (socket) =>
      new Promise<unknown>((resolve, reject) => {
        let buffer = "";
        let settled = false;

        const finish = (fn: () => void) => {
          if (settled) return;
          settled = true;
          clearTimeout(timer);
          socket.removeAllListeners();
          socket.destroy();
          fn();
        };

        const timer = setTimeout(() => {
          finish(() =>
            reject(
              new Error(
                `AgenUnLink timed out after ${timeoutMs}ms on 127.0.0.1:${port}. The Unreal Editor most likely ` +
                  `parked its main thread because its window is unfocused or has been idle — a backgrounded ` +
                  `Editor stops processing until it regains focus. Click the Unreal Editor window once to wake ` +
                  `it, then retry. (It may instead be busy with a blocking editor task — retry shortly.)`,
              ),
            ),
          );
        }, timeoutMs);

        socket.on("data", (chunk: Buffer) => {
          buffer += chunk.toString("utf8");
          const nl = buffer.indexOf("\n");
          if (nl < 0) return; // wait for the full line
          const line = buffer.slice(0, nl);
          let resp: AgenUnLinkResponse;
          try {
            resp = JSON.parse(line) as AgenUnLinkResponse;
          } catch (e) {
            finish(() => reject(new Error(`AgenUnLink sent malformed JSON: ${(e as Error).message}`)));
            return;
          }
          if (resp.ok) finish(() => resolve(resp.data));
          else {
            const msg = resp.error ?? "AgenUnLink returned an error";
            finish(() =>
              reject(
                new Error(
                  msg === "unauthorized"
                    ? `${msg} Restart the terminal session so the CLI picks up the current editor token.`
                    : msg,
                ),
              ),
            );
          }
        });

        socket.on("error", (err: Error) => {
          finish(() =>
            reject(
              new Error(
                `Lost the AgenUnLink connection on 127.0.0.1:${port} (${err.message}). ` +
                  `Open your Unreal Editor project with the AgenUnLink plugin enabled, then try again.`,
              ),
            ),
          );
        });

        socket.on("close", () => {
          finish(() =>
            reject(
              new Error(
                "AgenUnLink closed the connection before responding — this usually means the Editor is busy with " +
                  "a blocking editor task. The bridge recovers within a few seconds; " +
                  "call the tool again — do not switch to another approach.",
              ),
            ),
          );
        });

        socket.write(JSON.stringify({ id, command, token: sessionToken(), project: requestProject(), params }) + "\n");
      }),
  );
}
