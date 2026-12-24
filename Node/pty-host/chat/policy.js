// Decides which actions may go ahead and which must wait for the person. Anything not listed here asks.
const fs = require('node:fs');
const path = require('node:path');

// Our own MCP server's tools, and only ours: another server could also expose an "agen_..." name.
const SERVER = 'agenunlink';
const PREFIX = `mcp__${SERVER}__`;
const ours = (tool) => (tool.startsWith(PREFIX) ? tool.slice(PREFIX.length) : null);

const GOES_AHEAD = new Set([
  // looking
  'agen_ping', 'agen_get_project_info', 'agen_read_console', 'agen_get_compile_errors', 'agen_get_level_hierarchy',
  'agen_get_selection', 'agen_find_assets', 'agen_graph_build', 'agen_graph_status', 'agen_graph_query',
  'agen_graph_systems', 'agen_graph_name_systems', 'agen_audit_level', 'agen_audit_assets', 'agen_perf_start',
  'agen_perf_status', 'agen_perf_report', 'agen_find_actors', 'agen_get_actor', 'agen_capture_screenshot',
  'agen_memory_list', 'agen_memory_search', 'agen_memory_append',
  // level edits that Unreal can undo, and running the game
  'agen_create_actor', 'agen_modify_actor', 'agen_manage_component', 'agen_set_component_properties',
  'agen_set_selection', 'agen_playmode', 'agen_run_tests', 'agen_refresh_assets',
]);
// The CLI's own bookkeeping: touches nothing of the user's.
const INTERNAL = new Set(['TodoWrite', 'TaskCreate', 'TaskUpdate', 'TaskList', 'TaskGet', 'ToolSearch']);
const READERS = new Set(['Read', 'Glob', 'Grep', 'LS']);
const WRITERS = new Set(['Write', 'Edit', 'MultiEdit', 'NotebookEdit']);
const MAX_CODE = 20000;

/** Follow links even when the last part of the path does not exist yet. */
function real(p) {
  let dir = path.resolve(p);
  const tail = [];
  for (;;) {
    try { return path.join(fs.realpathSync.native(dir), ...tail); } catch (_) { /* not there yet */ }
    const up = path.dirname(dir);
    if (up === dir) return path.resolve(p);
    tail.unshift(path.basename(dir));
    dir = up;
  }
}
const CONTROL = /[\p{Cc}\u2028\u2029]/u; // every control character, and the two line breaks outside that set
/**
 * True for a path that every program reads the same way. Spaces at either end, a control character or a ~ at the
 * start (a CLI may read it as the home folder) could mean one place to Node and another to the AI.
 */
const plain = (p) => typeof p === 'string' && p === p.trim() && !p.startsWith('~') && !CONTROL.test(p);
/** A path for a card or a key: in full, or exactly as written when it is not plain, so the oddity shows. */
const where = (cwd, p) => (plain(p) ? path.resolve(cwd, p) : JSON.stringify(p));
const nameOf = (cwd, p) => path.basename(plain(p) ? path.resolve(cwd, p) : String(p));
/** Anything that is not a plain path counts as outside. */
function inside(root, p) {
  if (!plain(p)) return false;
  // Judged by its text alone: Windows would sign in to the other computer as soon as anything looks at the path.
  const at = path.resolve(root, p);
  if (/^[\\/]{2}/.test(at) && path.parse(at).root.toLowerCase() !== path.parse(path.resolve(root)).root.toLowerCase()) return false;
  const rel = path.relative(real(root), real(at));
  return rel === '' || (rel !== '..' && !rel.startsWith('..' + path.sep) && !path.isAbsolute(rel));
}

const clip = (s) => {
  s = String(s == null ? '' : s);
  return s.length > MAX_CODE ? s.slice(0, MAX_CODE) + '\n… (shortened)' : s;
};
const mark = (s, m) => String(s == null ? '' : s).split('\n').map((l) => m + l).join('\n');

const relOf = (cwd, p) => path.relative(real(cwd), real(path.resolve(cwd, p))).replace(/\\/g, '/');
/**
 * Files that can change what runs on this PC later, without anyone starting it: dot folders (.git, .claude), settings,
 * scripts and build scripts, project and plugin files, and the notes every AI here is told to follow. A name Windows
 * would read as another one counts too. "Allow for this chat" and "Approve for me" never cover them.
 */
const runsLater = (rel) => /(^|\/)\.|[. ](\/|$)|:|(^|\/)config\/|(^|\/)content\/python\/|\.(py|pyw|cs|bat|cmd|ps1|psm1|sh|vbs|js|exe|dll|lnk|uproject|uplugin)$|(^|\/)(claude|agents|gemini)\.md$/i.test(rel);
const unique = (list) => [...new Set(list)];

function describeWrite(tool, input, cwd) {
  // Every path the request names is judged: a tool may use either one.
  const paths = [input.file_path, input.notebook_path].filter((p) => p != null);
  if (!paths.length) paths.push('.');
  const out = paths.filter((p) => !inside(cwd, p));
  const rels = out.length ? [] : unique(paths.map((p) => relOf(cwd, p)));
  const name = nameOf(cwd, paths[0]);
  const folder = rels.length ? path.posix.dirname(rels[0]) : '';
  const exists = !out.length && fs.existsSync(path.resolve(cwd, paths[0]));
  const edits = tool === 'MultiEdit' ? input.edits || [] : tool === 'Edit' ? [input] : null;
  return {
    key: !out.length && !rels.some(runsLater) ? 'files' : 'file:' + unique(paths.map((p) => where(cwd, p).toLowerCase())).join('|'),
    title: exists ? `Change ${name}?` : `Create ${name}?`,
    // Every path is named, also the ones inside the project: the request touches them all.
    detail: out.length ? `wants to write outside your project: ${unique(paths.map((p) => where(cwd, p))).join(' and ')}`
      : rels.length > 1 ? `wants to change ${rels.join(' and ')}.`
        : exists ? `wants to edit ${rels[0]}.`
          : `wants to add ${name} to ${folder === '.' ? 'your project folder' : folder}.`,
    code: clip(edits ? edits.map((e) => mark(e.old_string, '- ') + '\n' + mark(e.new_string, '+ ')).join('\n\n')
      : input.content != null ? input.content : input.new_source),
  };
}

const verbOf = (c) => (c.kind === 'delete' ? 'Delete' : c.kind === 'add' ? 'Create' : 'Change');
const ordinary = (cwd, p) => inside(cwd, p) && !runsLater(relOf(cwd, p));
/** A path with what is special about it. */
const named = (cwd, p) => (!inside(cwd, p) ? `${where(cwd, p)} (outside your project)` : relOf(cwd, p) + (ordinary(cwd, p) ? '' : ' (can run or take effect by itself later)'));
/** Every file first, then what happens to each, indented and shortened one by one: no change can hide or imitate a name. */
function listing(list, cwd) {
  const head = (c) => `${verbOf(c)} ${[c.path, c.to].filter((p) => p != null && p !== '').map((p) => named(cwd, p)).join(' to ')}`;
  const room = Math.max(400, Math.floor(MAX_CODE / list.length));
  const cut = (s) => (s.length > room ? s.slice(0, room) + '\n… (shortened)' : s);
  return [list.map(head).join('\n'), ...list.filter((c) => c.diff).map((c) => head(c) + '\n' + mark(cut(String(c.diff)), '  '))].join('\n\n');
}

const pathsOf = (input) => (input.changes || []).flatMap((c) => [c.path, c.to]).filter((p) => p != null && p !== '');
function describePatch(input, cwd) {
  const list = input.changes || [], paths = pathsOf(input);
  if (!paths.length) return { key: '', title: 'Change files?', detail: "wants to change files, but didn't say which.", code: '' };
  const out = paths.filter((p) => !inside(cwd, p));
  const rel = (p) => (inside(cwd, p) ? relOf(cwd, p) : where(cwd, p));
  const special = unique(paths.filter((p) => inside(cwd, p) && !ordinary(cwd, p)).map(rel));
  const deletes = list.some((c) => c.kind === 'delete');
  return {
    key: !out.length && !deletes && !paths.some((p) => runsLater(rel(p))) ? 'files' : 'file:' + paths.map((p) => where(cwd, p).toLowerCase()).join('|') + (deletes ? ':delete' : ''),
    title: list.length === 1 ? `${verbOf(list[0])} ${nameOf(cwd, paths[0])}?` : `Change ${list.length} files?`,
    detail: out.length ? `wants to write outside your project: ${unique(out.map((p) => where(cwd, p))).join(' and ')}` : list.length === 1 ? `wants to ${verbOf(list[0]).toLowerCase()} ${rel(paths[0])}.` : `wants to change ${list.length} files in your project.${special.length ? ` ${special.join(' and ')} can run or take effect by itself later.` : ''}`,
    code: list.length === 1 ? clip(list[0].diff) : listing(list, cwd),
  };
}

/** Free writing in a folder. The changes that come with the request run right after the yes, so each one is named. */
function describeGrant(input, cwd) {
  const list = input.changes || [], special = pathsOf(input).filter((p) => !ordinary(cwd, p));
  return {
    key: 'grant:' + where(cwd, input.root).toLowerCase(),
    title: 'Allow changes in a whole folder?',
    detail: `wants to change any file in ${where(cwd, input.root)} for the rest of this chat, without asking again. That includes scripts and settings.${inside(cwd, input.root) ? '' : ' This folder is outside your project.'}${special.length ? ` It starts with ${unique(special.map((p) => named(cwd, p))).join(' and ')}.` : ''}`,
    code: list.length ? listing(list, cwd) : "It didn't say which files come first.",
  };
}

// Details starting with a lower-case verb are shown after the assistant's name ("Claude wants to ...").
function describe(tool, input, cwd) {
  const mine = ours(tool);
  const targets = Array.isArray(input.targets) ? input.targets.map(String) : [];
  if (WRITERS.has(tool)) return describeWrite(tool, input, cwd);
  if (tool === 'Patch') return describePatch(input, cwd);
  if (tool === 'Grant') return describeGrant(input, cwd);
  if (READERS.has(tool)) {
    const places = placesOf(input);
    const filters = filtersOf(tool, input);
    // The key holds the tool, the places and every filter, so "allow for this chat" covers only this exact request.
    return { key: JSON.stringify([tool, places, filters]), title: 'Look outside your project?', detail: `wants to look at ${places.map((p) => (plain(p) ? p : JSON.stringify(p))).join(' and ') || 'another folder'}.`, code: clip(filters.map((f) => (typeof f === 'string' ? f : JSON.stringify(f))).join('\n')) };
  }
  if (tool === 'Bash' || tool === 'PowerShell') {
    return { key: 'cmd:' + input.command, title: 'Run a command?', detail: 'wants to run a command on your computer' + (input.description ? `: ${input.description}` : '.'), code: clip(input.command) };
  }
  if (tool === 'WebFetch') {
    let host = '';
    try { host = new URL(input.url).host; } catch (_) { /* the address is shown below */ }
    return { key: 'web:' + (host || input.url), title: `Open ${host || 'a web page'}?`, detail: 'wants to read a web page.', code: clip(input.url) };
  }
  if (tool === 'WebSearch') return { key: 'websearch', title: 'Search the web?', detail: 'wants to look something up online.', code: clip(input.query) };

  if (mine === 'agen_delete_actors') {
    return { key: mine, title: targets.length === 1 ? 'Delete an object?' : `Delete ${targets.length} objects?`, detail: 'wants to remove this from your level.', code: clip(targets.join('\n')) };
  }
  if (mine === 'agen_manage_level') {
    const title = { save: 'Save your level?', create: 'Create a new level?' }[input.action] || 'Open another level?';
    return { key: `${mine}:${input.action}:${!!input.force}`, title, detail: input.force ? 'wants to do this and throw away unsaved changes.' : `wants to ${input.action} a level.`, code: clip(input.path) };
  }
  if (mine === 'agen_manage_asset') {
    const verb = { move: 'Move', copy: 'Copy', delete: 'Delete' }[input.action] || 'Replace';
    return { key: `${mine}:${JSON.stringify([input.action, input.path, input.destination])}`, title: `${verb} ${path.posix.basename(String(input.path || 'a file'))}?`, detail: "This changes files in your project. Ctrl+Z can't undo it.", code: clip([input.path, input.destination].filter(Boolean).join('\nto ')) };
  }
  if (mine === 'agen_execute_code') return { key: 'code:' + input.code, title: 'Run code inside Unreal?', detail: 'wants to run this Python code in your editor.', code: clip(input.code) };
  if (mine === 'agen_execute_console_command') return { key: 'console:' + input.command, title: 'Run an Unreal console command?', detail: 'wants to run this in the Unreal console.', code: clip(input.command) };
  if (mine === 'agen_apply_fixes') {
    return { key: mine, title: 'Apply performance fixes?', detail: "Ctrl+Z can undo level changes, but not changes to textures, sounds or meshes.", code: clip((input.fixes || []).map((f) => `${f.type}  ${f.target}`).join('\n')) };
  }
  const shown = tool.replace(/^mcp__/, '').replace(/__/g, ' / ');
  return { key: 'tool:' + tool, title: `Use ${shown}?`, detail: "wants to use a tool that AgenUnLink doesn't know.", code: clip(JSON.stringify(input, null, 2)) };
}

const MAX_COMBINATIONS = 64;
/** Every place a reader names. A call can carry both, and each must be inside the project. */
const placesOf = (input) => [input.file_path, input.path].filter((p) => p != null);
/** The filters of a search: Grep's "glob" or Glob's "pattern", each one a text or a list of texts. */
const filtersOf = (tool, input) => [tool === 'Glob' ? input.pattern : input.glob].flat().filter((f) => f != null);

/**
 * True only for a search filter that cannot match anything outside the project once its braces are expanded.
 * It judges what the filter matches, not how it is spelled; whatever it cannot be sure of asks.
 */
function staysInside(filter) {
  if (typeof filter !== 'string') return false;
  const f = filter.startsWith('!') ? filter.slice(1) : filter; // "!" leaves files out
  if (/[\[\]():~]/.test(f) || CONTROL.test(f)) return false;
  // One level of {a,b}: split into fixed parts and option lists, then expand every combination.
  const parts = [];
  let text = '', options = null;
  for (const ch of f) {
    if (ch === '{') { if (options) return false; parts.push([text]); text = ''; options = []; }
    else if (ch === '}') { if (!options) return false; options.push(text); parts.push(options); text = ''; options = null; }
    else if (ch === ',' && options) { options.push(text); text = ''; }
    else text += ch;
  }
  if (options) return false;
  parts.push([text]);
  let all = [''];
  for (const opts of parts) {
    if (all.length * opts.length > MAX_COMBINATIONS) return false;
    all = all.flatMap((a) => opts.map((o) => a + o));
  }
  // A backslash can be a separator or an escape, so ".." is looked for as written and with every backslash removed.
  return all.every((x) => !/^[\\/]/.test(x) && !x.includes('..') && !x.replace(/\\/g, '').includes('..'));
}

/** True for an asset path in the project's own Content folder where no file is yet. */
function newAsset(p, cwd) {
  const m = plain(p) && /^\/Game\/([^.:*?"<>|\\]+)(?:\.[^./:*?"<>|\\]+)?$/.exec(p);
  if (!m) return false;
  const file = path.resolve(cwd, 'Content', m[1]);
  return inside(path.join(cwd, 'Content'), file) && !fs.existsSync(file + '.uasset') && !fs.existsSync(file + '.umap');
}

function safe(tool, input, cwd) {
  if (INTERNAL.has(tool)) return true;
  if (READERS.has(tool)) {
    const places = placesOf(input);
    return (places.length ? places : ['.']).every((p) => inside(cwd, p)) && filtersOf(tool, input).every(staysInside);
  }
  const mine = ours(tool);
  if (!mine) return false;
  if (GOES_AHEAD.has(mine)) return true;
  // A new colour means a new material file, so asking each time would be noise. Replacing a file still asks.
  return mine === 'agen_manage_asset' && /^create_(material|blueprint)$/.test(input.action || '') && newAsset(input.path, cwd);
}

const LOOKERS = /^(cat|type|head|tail|ls|dir|wc|grep|rg|findstr|pwd|gc|gci|sls|get-(content|childitem|location)|select-(string|object)|measure-object|sort-object)$/i;
const CURLY_QUOTE = /[\u{2018}-\u{201f}]/u; // PowerShell takes them for quotes
/**
 * True for a PowerShell line that can only look. Codex's own summary of a command says what it is for, not what else it
 * does: "rg --pre x.exe" counts as a search there. Whatever this cannot be sure of asks.
 */
function onlyLooks(command) {
  const line = String(command || '');
  // An escaped quote could end a text for the shell and not for us. Two slashes at the start of a word: another computer.
  if (CONTROL.test(line) || CURLY_QUOTE.test(line) || /[\\`^]["']|\\\\|(^|[\s"'=])\/\//.test(line)) return false;
  const outside = line.replace(/'[^']*'|"[^"$`]*"/g, 'q');
  if (/[;&<>`$(){}@"']|\|\|/.test(outside)) return false;
  const bare = line.replace(/["'\\]/g, '');
  if (/(^|\s)(--(pre|hostname-bin|search-zip)|-[a-z]*z[a-z]*(\s|$)|\w{2,}:)/i.test(bare)) return false;
  return outside.split('|').every((part) => LOOKERS.test(part.trim().split(/\s+/)[0]));
}

/**
 * "Approve for me" for a CLI that leaves the judging to us: ordinary edits inside the project, level edits Unreal can
 * undo, and commands that only look. Everything else still asks.
 */
function routine(tool, input, cwd) {
  if (tool === 'Patch') return describePatch(input, cwd).key === 'files';
  if (tool === 'Bash') return input.looksOnly === true && onlyLooks(input.command) && Array.isArray(input.places) && input.places.every((p) => inside(cwd, p));
  return ours(tool) === 'agen_delete_actors' || tool === 'WebSearch';
}

/** @returns {{allow:boolean,key:string,title:string,detail:string,code:string}} */
function decide(tool, input, { mode, cwd, allowed, judge }) {
  input = input || {};
  if (mode === 'full' || safe(tool, input, cwd)) return { allow: true, key: '', title: '', detail: '', code: '' };
  const d = describe(tool, input, cwd);
  return { allow: (!!d.key && allowed.has(d.key)) || (!!judge && mode === 'auto' && routine(tool, input, cwd)), ...d };
}

module.exports = { decide, staysInside, ours, inside, SERVER, GOES_AHEAD };