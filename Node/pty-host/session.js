const { encode, Decoder, T } = require('./protocol');

/** The host's own settings and the bridge token. Windows ignores case in the names of variables. */
const isHostSecret = (name) => /^(UBPTY_.*|AGEN_UNLINK_TOKEN)$/i.test(name);
const MAX_PREAUTH_BYTES = 4096;

/** Removes the host's settings and secrets from `env` itself. */
function removeSecrets(env) {
  for (const name of Object.keys(env)) if (isHostSecret(name)) delete env[name];
  return env;
}

/** Child environment: parent env with TERM set and host secrets removed. */
function scrubEnv(env) {
  return removeSecrets({ ...env, TERM: 'xterm-256color' });
}

/** Parse a RESIZE payload -> {cols, rows} clamped, or null if malformed. */
function parseResize(payload) {
  if (!payload || payload.length < 4) return null;
  const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
  return { cols: clamp(payload.readUInt16BE(0), 2, 1000), rows: clamp(payload.readUInt16BE(2), 1, 500) };
}

/**
 * Handle one accepted socket. `ctx` = { token, term, state } where state = { client, ring, cols, rows }.
 * An unauthenticated socket never affects the live client; the old client is evicted only after AUTH succeeds.
 */
function handleConnection(sock, ctx) {
  const { token, term, state } = ctx;
  const dec = new Decoder();
  let authed = false;
  let preAuthBytes = 0;

  const dispatch = (f) => {
    if (!authed) {
      if (f.type === T.AUTH && token.length > 0 && f.payload.toString() === token) {
        authed = true;
        if (state.client && state.client !== sock) { try { state.client.destroy(); } catch (_) {} }
        state.client = sock;
        const hello = Buffer.alloc(4); hello.writeUInt16BE(state.cols, 0); hello.writeUInt16BE(state.rows, 2);
        sock.write(encode(T.HELLO, hello));
        if (state.ring.length) sock.write(encode(T.OUTPUT, state.ring));
      } else { sock.destroy(); }
      return;
    }
    if (f.type === T.INPUT) term.write(f.payload.toString('utf8'));
    else if (f.type === T.RESIZE) {
      const r = parseResize(f.payload);
      if (!r) return;
      state.cols = r.cols; state.rows = r.rows;
      try { term.resize(r.cols, r.rows); } catch (_) {}
    } else if (f.type === T.PING) sock.write(encode(T.PONG, Buffer.alloc(0)));
  };

  sock.on('data', (chunk) => {
    try {
      if (!authed) {
        preAuthBytes += chunk.length;
        if (preAuthBytes > MAX_PREAUTH_BYTES) { sock.destroy(); return; }
      }
      for (const f of dec.push(chunk)) {
        dispatch(f);
        if (sock.destroyed) return;
      }
    } catch (_) { sock.destroy(); }
  });
  sock.on('close', () => { if (state.client === sock) state.client = null; });
  sock.on('error', () => {});
}

module.exports = { removeSecrets, scrubEnv, parseResize, handleConnection, MAX_PREAUTH_BYTES };
