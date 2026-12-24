const net = require('node:net');
const pty = require('node-pty');
const { encode, T } = require('./protocol');
const { removeSecrets, scrubEnv, handleConnection } = require('./session');

const TOKEN = process.env.UBPTY_TOKEN || '';
const CMD = process.env.UBPTY_CMD;
const ARGS = JSON.parse(process.env.UBPTY_ARGS || '[]');
const CWD = process.env.UBPTY_CWD || process.cwd();
const PARENT_PID = process.env.UBPTY_PARENT_PID ? Number(process.env.UBPTY_PARENT_PID) : 0;
const COLS = Number(process.env.UBPTY_COLS || 100);
const ROWS = Number(process.env.UBPTY_ROWS || 30);
const RING_MAX = 256 * 1024;
// Also from the host itself: node-pty starts programs of its own, which inherit its environment.
removeSecrets(process.env);

const state = { client: null, ring: Buffer.alloc(0), cols: COLS, rows: ROWS };

const term = pty.spawn(CMD, ARGS, {
  name: 'xterm-256color', cols: state.cols, rows: state.rows, cwd: CWD,
  env: scrubEnv(process.env),
});

function send(type, payload) { if (state.client) { try { state.client.write(encode(type, payload)); } catch (_) {} } }

term.onData((d) => {
  const b = Buffer.from(d, 'utf8');
  state.ring = Buffer.concat([state.ring, b]);
  if (state.ring.length > RING_MAX) state.ring = state.ring.subarray(state.ring.length - RING_MAX);
  send(T.OUTPUT, b);
});
term.onExit(({ exitCode }) => {
  const p = Buffer.alloc(4); p.writeInt32BE(exitCode | 0, 0);
  send(T.EXIT, p);
  setTimeout(() => process.exit(0), 50);
});

const server = net.createServer((sock) => handleConnection(sock, { token: TOKEN, term, state }));

server.listen(0, '127.0.0.1', () => {
  process.stdout.write(`UBPTY_PORT=${server.address().port}\n`);
});

if (PARENT_PID) {
  setInterval(() => {
    try { process.kill(PARENT_PID, 0); }
    catch (_) { try { term.kill(); } catch (_) {} process.exit(0); }
  }, 3000);
}
