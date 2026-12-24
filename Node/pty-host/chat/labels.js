// Turns tool calls into short plain-English steps. Repeats of the same key merge into one line.
const path = require('node:path');
const { ours } = require('./policy');

const n = (c, one, many) => (c === 1 ? one : `${c} ${many}`);
const fixed = (doing, did) => (c, done) => (done ? did : doing);
const counted = (doing, did, one, many) => (c, done) => `${done ? did : doing} ${n(c, one, many)}`;

const MINE = {
  agen_ping: fixed('Checking the connection', 'Checked the connection'),
  agen_get_project_info: fixed('Looking at your project', 'Looked at your project'),
  agen_read_console: fixed('Reading the Output Log', 'Read the Output Log'),
  agen_get_compile_errors: fixed('Checking that it compiles', 'Checked that it compiles'),
  agen_refresh_assets: fixed('Loading the changes into Unreal', 'Loaded the changes into Unreal'),
  agen_get_level_hierarchy: fixed('Looking at your level', 'Looked at your level'),
  agen_get_selection: fixed('Checking what you have selected', 'Checked what you have selected'),
  agen_find_assets: fixed('Searching your project', 'Searched your project'),
  agen_find_actors: fixed('Searching your level', 'Searched your level'),
  agen_get_actor: counted('Looking at', 'Looked at', 'an object', 'objects'),
  agen_create_actor: counted('Creating', 'Created', 'an object', 'objects'),
  agen_modify_actor: counted('Adjusting', 'Adjusted', 'an object', 'objects'),
  agen_delete_actors: fixed('Deleting objects', 'Deleted objects'),
  agen_manage_component: counted('Changing', 'Changed', 'a component', 'components'),
  agen_set_component_properties: counted('Changing', 'Changed', 'some settings', 'groups of settings'),
  agen_set_selection: fixed('Selecting objects', 'Selected objects'),
  agen_capture_screenshot: fixed('Taking a picture of the view', 'Took a picture of the view'),
  agen_run_tests: fixed('Running the tests', 'Ran the tests'),
  agen_execute_code: fixed('Running code in Unreal', 'Ran code in Unreal'),
  agen_execute_console_command: fixed('Using an Unreal console command', 'Used an Unreal console command'),
  agen_apply_fixes: fixed('Applying performance fixes', 'Applied performance fixes'),
  agen_audit_level: fixed('Checking the level for slow spots', 'Checked the level for slow spots'),
  agen_audit_assets: fixed('Checking your files for slow spots', 'Checked your files for slow spots'),
};
// tool -> action -> [doing, did] or [doing, did, one, many]
const BY_ACTION = {
  agen_playmode: {
    play: ['Starting the game', 'Started the game'], stop: ['Stopping the game', 'Stopped the game'],
    pause: ['Pausing the game', 'Paused the game'], unpause: ['Resuming the game', 'Resumed the game'],
    other: ['Checking the game', 'Checked the game'],
  },
  agen_manage_level: {
    save: ['Saving the level', 'Saved the level'], open: ['Opening a level', 'Opened a level'],
    create: ['Creating a level', 'Created a level'], other: ['Working on the level', 'Worked on the level'],
  },
  agen_manage_asset: {
    create_material: ['Creating', 'Created', 'a material', 'materials'], create_blueprint: ['Creating', 'Created', 'a Blueprint', 'Blueprints'],
    move: ['Moving', 'Moved', 'a file', 'files'], copy: ['Copying', 'Copied', 'a file', 'files'],
    delete: ['Deleting', 'Deleted', 'a file', 'files'], other: ['Changing', 'Changed', 'a file', 'files'],
  },
};
const GROUPS = [
  ['agen_graph_', 'Studying how your project fits together', 'Studied how your project fits together'],
  ['agen_perf_', 'Measuring performance', 'Measured performance'],
  ['agen_memory_', 'Checking project notes', 'Checked project notes'],
];

/** @returns {{key:string, text:(count:number, done:boolean)=>string}} */
function describe(tool, input) {
  input = input || {};
  const mine = ours(tool);
  if (mine && BY_ACTION[mine]) {
    const a = (Object.hasOwn(BY_ACTION[mine], input.action) && BY_ACTION[mine][input.action]) || BY_ACTION[mine].other;
    return { key: `${mine}:${input.action}`, text: a.length === 2 ? fixed(...a) : counted(...a) };
  }
  if (mine && MINE[mine]) return { key: mine, text: MINE[mine] };
  const group = mine && GROUPS.find((g) => mine.startsWith(g[0]));
  if (group) return { key: group[0], text: fixed(group[1], group[2]) };

  const file = path.win32.basename(String(input.file_path || input.notebook_path || input.path || 'a file'));
  switch (tool) {
    case 'Read': return { key: 'Read ' + file, text: fixed(`Reading ${file}`, `Read ${file}`) };
    case 'Write': return { key: 'Write ' + file, text: fixed(`Writing ${file}`, `Wrote ${file}`) };
    case 'Edit': case 'MultiEdit': case 'NotebookEdit': return { key: 'Edit ' + file, text: fixed(`Changing ${file}`, `Changed ${file}`) };
    case 'Patch': {
      const list = input.changes || [], one = list.length === 1 ? path.win32.basename(String(list[0].path)) : '';
      const [doing, did] = one && list[0].kind === 'add' ? ['Writing', 'Wrote'] : one && list[0].kind === 'delete' ? ['Deleting', 'Deleted'] : ['Changing', 'Changed'];
      return { key: 'Patch ' + (one || list.length), text: fixed(`${doing} ${one || 'files'}`, `${did} ${one || list.length + ' files'}`) };
    }
    case 'Glob': case 'Grep': case 'LS': return { key: 'search', text: fixed('Searching your project', 'Searched your project') };
    case 'Bash': case 'PowerShell': return { key: 'command', text: counted('Running', 'Ran', 'a command', 'commands') };
    case 'WebSearch': return { key: 'web', text: fixed('Searching the web', 'Searched the web') };
    case 'WebFetch': return { key: 'page', text: counted('Reading', 'Read', 'a web page', 'web pages') };
    case 'TodoWrite': case 'TaskCreate': case 'TaskUpdate': case 'TaskList': case 'TaskGet':
      return { key: 'plan', text: fixed('Planning the steps', 'Planned the steps') };
    case 'ToolSearch': return { key: 'tools', text: fixed('Getting its tools ready', 'Got its tools ready') };
    case 'Task': case 'Agent': return { key: 'helper', text: counted('Using', 'Used', 'a helper', 'helpers') };
    case 'AskUserQuestion': return { key: 'question', text: fixed('Asking you a question', 'Asked you a question') };
    default: {
      const shown = tool.replace(/^mcp__/, '').replace(/__/g, ' / ');
      return { key: tool, text: (c, done) => `${done ? 'Used' : 'Using'} ${shown}${c > 1 ? ` ${c} times` : ''}` };
    }
  }
}
module.exports = { describe };