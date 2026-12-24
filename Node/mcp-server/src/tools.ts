import { z } from "zod";
import { agenUnLinkRequest } from "./agenUnLinkClient.js";
import { memoryTools } from "./memory.js";

/** How long the editor waits for its game thread, and how long this server waits for the editor, per command. The editor gives up first. */
export const DEFAULT_BUDGET = { editorMs: 12000, clientMs: 15000 };
export const BUDGETS: Record<string, { editorMs: number; clientMs: number }> = {
  ping: { editorMs: 0, clientMs: 5000 },
  execute_code: { editorMs: 18000, clientMs: 20000 },
  apply_fixes: { editorMs: 55000, clientMs: 60000 },
};

const REF = "id, label path 'Parent/Child', or label";
const vec3 = z.union([
  z.array(z.number()).length(3),
  z.object({ x: z.number().optional(), y: z.number().optional(), z: z.number().optional() }),
]);
const rot3 = z.union([
  z.array(z.number()).length(3),
  z.object({ pitch: z.number().optional(), yaw: z.number().optional(), roll: z.number().optional() }),
]);

export interface ToolDef {
  name: string;
  description: string;
  schema: z.ZodRawShape;
  run: (port: number, args: Record<string, unknown>) => Promise<unknown>;
}

/** A tool that passes its arguments on under its own name without the prefix. */
function bridgeTool(command: string, description: string, schema: z.ZodRawShape = {}): ToolDef {
  const { clientMs } = BUDGETS[command] ?? DEFAULT_BUDGET;
  return { name: `agen_${command}`, description, schema, run: (port, args) => agenUnLinkRequest(port, command, args, clientMs) };
}

/**
 * The MCP tools exposed to the CLI. Each forwards a command to the live Unreal Editor over the TCP bridge.
 * These deliberately cover only what the filesystem CANNOT give the CLI — live editor state — since the CLI
 * already reads/writes the project's files with its built-in tools.
 */
export const tools: ToolDef[] = [
  {
    name: "agen_ping",
    description:
      "Health probe. Answers from the bridge's socket thread WITHOUT touching the editor's game thread, so it " +
      "still replies while the Editor is busy. Call this FIRST whenever another agen_* tool times out — it " +
      "tells you which half is actually broken:\n" +
      "  • no response at all → the bridge really is down (Unreal Editor closed, or the plugin failed to load).\n" +
      "  • ok with mainThreadResponsive:true → bridge and Editor are both fine; that one command is slow.\n" +
      "  • ok with mainThreadResponsive:false → the bridge is fine and the editor's game thread is BLOCKED " +
      "(asset import, shader compile, modal dialog or progress bar) or the Editor is parked. Do NOT report " +
      "this as a bridge failure, do NOT tell the user to click the Editor if it is blocked, and do NOT fall " +
      "back to writing editor scripts — read 'verdict', tell the user what the editor is busy with, and retry.",
    schema: {},
    // Short timeout: this must never touch the main thread, so a slow answer is itself a failure signal.
    run: (port) => agenUnLinkRequest(port, "ping", {}, BUDGETS.ping.clientMs),
  },
  bridgeTool(
    "get_project_info",
    "Get the open Unreal project's facts: engine version, project path and name, company, platform, renderer settings, the active level, the loaded levels, and whether Play-In-Editor is running or code is compiling. Check this instead of asking the user which level is open or whether the game is running.",
  ),
  bridgeTool(
    "read_console",
    "Read recent messages of the editor's Output Log (errors, warnings, logs). Use this to see runtime problems, e.g. after the user runs the game, or to review a project for issues. Filter by type and limit the count. ALWAYS check the log here (and agen_get_compile_errors) yourself before asking the user about errors.",
    {
      type: z.enum(["all", "error", "warning", "log"]).optional().describe("Filter by message type. Default 'all'."),
      max: z.number().int().positive().max(500).optional().describe("Max messages to return (default 50)."),
    },
  ),
  bridgeTool(
    "get_compile_errors",
    "Get the current C++ errors and warnings of the latest Live Coding compile, and the errors of Blueprints that do not compile. ALWAYS call this after creating or editing C++ files (following agen_refresh_assets): if errorCount > 0, read the messages and fix the code before finishing.",
  ),
  bridgeTool(
    "refresh_assets",
    "Ask the editor to rescan changed content files and to compile C++ with Live Coding. Call this after writing or editing C++ files. It answers {scheduled:true} at once, BEFORE the work starts, so the isCompiling it returns is the OLD value. Then poll agen_get_compile_errors until isCompiling is false and read errorCount. Read note: it says when C++ was not compiled. New classes and changed headers need a full build with the editor closed.",
  ),
  bridgeTool(
    "get_level_hierarchy",
    "Get the Actors of the loaded levels as a tree by attachment: id, name (label), label path, class, hidden, component classes, and children, down to a depth. The ids can be passed straight to agen_get_actor / agen_modify_actor / agen_manage_component. ALWAYS call this (or agen_find_actors) instead of asking the user what is in the level.",
    {
      maxDepth: z.number().int().positive().max(8).optional().describe("Max tree depth (default 3)."),
    },
  ),
  bridgeTool(
    "get_selection",
    "Get what is selected in the editor: Actors in the level and assets in the Content Browser. Read-only - to change the selection use agen_set_selection.",
  ),
  bridgeTool(
    "find_assets",
    "Search the project's assets by name. query is part of the asset's name and may hold the filters class:<ClassName> and path:</Game/Folder>, e.g. 'wood class:Material', 'class:Blueprint path:/Game/Props'. Returns object paths and classes. Read-only - to move, copy, delete or create assets use agen_manage_asset.",
    {
      query: z.string().describe("Part of the name, with optional class:<ClassName> and path:</Game/...> filters."),
      max: z.number().int().positive().max(500).optional().describe("Max results (default 100)."),
    },
  ),
  bridgeTool(
    "create_actor",
    "Create an Actor in the current level - use THIS, never a Python or editor script, to add Actors. Give one of: class (a native class such as 'PointLight' or '/Script/Engine.StaticMeshActor', or a Blueprint path such as '/Game/BP/BP_Door'), copyFrom (duplicate one existing Actor; Actors attached under it are not copied), or shape (cube/sphere/cylinder/cone/plane, 100 cm across at scale 1). With none of them an empty Actor is made. If several are given, class wins, then copyFrom, then shape. Optional name (label), parent, location in centimetres, rotation as pitch, yaw, roll in degrees, scale. Returns the new Actor's id for follow-up calls, with its class, mobility and transform. Undo-able; the level is marked dirty, not saved.",
    {
      name: z.string().optional().describe("Label for the new Actor; the editor adds a number if it is taken."),
      shape: z.enum(["cube", "sphere", "cylinder", "cone", "plane"]).optional()
        .describe("Create a basic shape (a StaticMeshActor with an engine mesh)."),
      class: z.string().optional()
        .describe("Actor class to spawn: '/Script/Module.Class', a Blueprint asset path, or a class name."),
      copyFrom: z.string().optional().describe(`Duplicate this existing Actor (${REF}).`),
      parent: z.string().optional()
        .describe(`Attach the new Actor to this Actor (${REF}). A new Actor that is less mobile than its parent takes the parent's mobility.`),
      location: vec3.optional().describe("Location in centimetres: [x,y,z] or {x,y,z}."),
      rotation: rot3.optional().describe("Rotation as pitch, yaw, roll in degrees: [pitch,yaw,roll] or {pitch,yaw,roll}."),
      scale: vec3.optional().describe("Scale multiplier: [x,y,z] or {x,y,z}; always relative to the parent."),
      worldSpace: z.boolean().optional()
        .describe("Treat location/rotation as world space (default false = relative to the parent)."),
    },
  ),
  bridgeTool(
    "modify_actor",
    "Modify an existing level Actor: rename it (label), re-parent it (parent:'' detaches), hide or show it, replace its tags, put it in an Outliner folder, set its mobility, and/or set its transform (relative to the attach parent by default, worldSpace:true for world; location in centimetres, rotation as pitch, yaw, roll in degrees). Pass only the fields you want to change. Target it by id (from any read tool), label path 'Parent/Child', or label. NOT for component properties - use agen_set_component_properties. Returns the Actor's state after the change. Undo-able; the level is marked dirty, not saved.",
    {
      target: z.string().describe(`Actor to modify: ${REF}.`),
      name: z.string().optional().describe("New label."),
      parent: z.string().optional().describe(`New attach parent (${REF}), or '' to detach. World position is kept.`),
      hidden: z.boolean().optional().describe("Hide (true) or show (false) the Actor, in game and in the level viewport."),
      tags: z.array(z.string()).optional().describe("Replaces the Actor's whole tag list."),
      folder: z.string().optional().describe("Outliner folder path such as 'Props/Crates'; '' for no folder."),
      mobility: z.enum(["Static", "Stationary", "Movable"]).optional()
        .describe("Root component mobility. Raising it also raises the Actors attached under this one."),
      location: vec3.optional().describe("Location in centimetres: [x,y,z] or {x,y,z}."),
      rotation: rot3.optional().describe("Rotation as pitch, yaw, roll in degrees: [pitch,yaw,roll] or {pitch,yaw,roll}."),
      scale: vec3.optional().describe("Scale multiplier: [x,y,z] or {x,y,z}; always relative to the parent."),
      worldSpace: z.boolean().optional().describe("Location/rotation in world space (default relative to the parent)."),
    },
  ),
  bridgeTool(
    "delete_actors",
    "Delete one or more level Actors. Each target is an id, a label path 'Parent/Child', or a label. Actors attached under a deleted Actor are NOT deleted: they are detached and stay where they are, so list them too if they should go. Every target gets its own entry in results with ok true or false; one bad target does not stop the others, so read them. Undo-able; the level is marked dirty, not saved.",
    {
      targets: z.array(z.string()).min(1).max(500).describe(`Actors to delete (each: ${REF}).`),
    },
  ),
  bridgeTool(
    "find_actors",
    "Find Actors in the loaded levels (hidden ones included) by label substring, exact label path, class, component class, and/or tag. Filters combine with AND; with no filter every Actor is listed, up to max. Returns id, name, path, class, hidden, tags and component classes for each match; total counts all matches and truncated says the list was cut at max. While Play-In-Editor runs it searches the playing world (world:'pie'). ALWAYS use this (or agen_get_level_hierarchy) instead of asking the user what is in the level.",
    {
      name: z.string().optional().describe("Case-insensitive substring of the Actor's label."),
      path: z.string().optional().describe("Exact label path 'Parent/Child'."),
      class: z.string().optional().describe("Only Actors of this class or a subclass (e.g. 'StaticMeshActor', '/Game/BP/BP_Door')."),
      component: z.string().optional().describe("Only Actors that have a component of this class (e.g. 'PointLightComponent')."),
      tag: z.string().optional().describe("Only Actors that carry this tag."),
      max: z.number().int().positive().max(500).optional().describe("Max matches (default 100)."),
    },
  ),
  bridgeTool(
    "get_actor",
    "Get one Actor in full: identity, class, level, parent, transform, tags, its own properties, and every component with its property names and current values - the SAME names agen_set_component_properties accepts. Call it before setting properties when you do not know a property name (typically on a project Blueprint or class); common engine names such as RelativeLocation, Intensity or StaticMesh need no lookup. Not needed to confirm a write: agen_set_component_properties already returns what it stored. Output is capped (25 array elements, 1024-character strings, about 16000 characters per component, about 32000 per reply); when truncated is true, call again with componentType to read one component, or 'Actor', alone.",
    {
      target: z.string().describe(`Actor: ${REF}.`),
      includeProperties: z.boolean().optional().describe("Include property values (default true)."),
      maxDepth: z.number().int().positive().max(6).optional().describe("How deep to expand nested structs (default 2)."),
      componentType: z.string().optional()
        .describe("Read properties of this one component only (its name or class), or 'Actor' for the Actor's own properties."),
      componentIndex: z.number().int().nonnegative().optional().describe("Which component of that class (default 0)."),
    },
  ),
  bridgeTool(
    "manage_component",
    "Add or remove a component on one level Actor (this Actor only, not its Blueprint). For add, componentType is a component class: a name ('PointLightComponent' or 'PointLight'), '/Script/Module.Class', or a Blueprint component path. For remove it is a class, with index picking the nth component of that class (default 0), or the component's own name as agen_get_actor lists it. Only components that were added to this Actor can be removed - not the root component and not components that come from the Actor's class or Blueprint. After adding, set its properties with agen_set_component_properties. Undo-able; the level is marked dirty, not saved.",
    {
      action: z.enum(["add", "remove"]).describe("Add or remove a component."),
      target: z.string().describe(`Actor: ${REF}.`),
      componentType: z.string().describe("Component class (name or path); for remove also a component name."),
      index: z.number().int().nonnegative().optional().describe("For remove: nth component of that class (default 0)."),
    },
  ),
  bridgeTool(
    "set_component_properties",
    "Set properties on a component of a level Actor, or on the Actor itself (componentType:'Actor'), exactly like editing the Details panel. properties is {name: value}: numbers/bools/strings, enum names, vectors as [x,y,z] or {x,y,z} (centimetres), rotators as [pitch,yaw,roll] or {pitch,yaw,roll} (pitch, yaw, roll in degrees), colours as {r,g,b,a} or '#RRGGBB', asset references as '/Game/...' paths, Actor references as an id, classes by name or path, arrays as JSON arrays (the whole array is replaced), structs as objects (only the named fields change). To set the SAME properties on several Actors, pass targets:[..] and do it in ONE call - do not call this once per Actor. The reply includes values: what each applied property holds after the write, read back from the object, so do NOT follow this with agen_get_actor just to confirm. Names are the engine's (RelativeLocation, Intensity, StaticMesh, bCastShadow or CastShadow); call agen_get_actor first only when you do not know a name. Failures are reported per property in failed, and per Actor in results when targets is used, while the rest apply - read them. Undo-able; the level is marked dirty, not saved.",
    {
      target: z.string().optional().describe(`One Actor: ${REF}. Use this OR targets.`),
      targets: z.array(z.string()).max(500).optional()
        .describe("Several Actors to apply the SAME properties to, in one call. Use instead of repeating the call."),
      componentType: z.string().describe("Component name or class, or 'Actor' for the Actor itself."),
      componentIndex: z.number().int().nonnegative().optional().describe("Which component of that class (default 0)."),
      properties: z.record(z.string(), z.unknown()).describe("Map of property name -> value."),
    },
  ),
  bridgeTool(
    "manage_level",
    "Save, open, or create levels (action: save|open|create). save writes the open level to disk - only call it once the user has agreed; a level that was never saved needs a path. open and create refuse to discard unsaved changes unless force:true, and refuse while Play-In-Editor runs. Loaded levels are also listed by agen_get_project_info.",
    {
      action: z.enum(["save", "open", "create"]).describe("Level operation."),
      path: z.string().optional().describe("Level path such as '/Game/Maps/Arena' (where to save / what to open / where the new level is saved)."),
      additive: z.boolean().optional().describe("For open: add it to the open level as a sublevel (default false)."),
      force: z.boolean().optional().describe("Discard unsaved changes for open/create (default false)."),
    },
  ),
  bridgeTool(
    "manage_asset",
    "Asset operations that keep references intact - NEVER move, copy or delete .uasset or .umap files with plain file commands, use this. Actions: move/copy/delete an asset (delete refuses while something uses it); create_blueprint from a level Actor (target) or a parent class (parent); create_material, either a new material with the parameters BaseColor, Metallic, Specular, Roughness and EmissiveColor, or an instance of the material given as parent, with properties as {parameter: value}. These cannot be undone. Read assetsDirty: true means the user still has to save the asset.",
    {
      action: z.enum(["move", "copy", "delete", "create_blueprint", "create_material"]).describe("Asset operation."),
      path: z.string().describe("Asset acted on, or created (e.g. '/Game/Materials/M_Red')."),
      destination: z.string().optional().describe("For move/copy: the new asset path."),
      target: z.string().optional().describe("For create_blueprint: the level Actor to make it from (" + REF + "). The Actor stays as it is."),
      parent: z.string().optional().describe("For create_blueprint: parent class (default Actor). For create_material: the material to make an instance of."),
      properties: z.record(z.string(), z.unknown()).optional().describe("For create_material: parameter name -> number, colour ([r,g,b] or '#RRGGBB') or texture path."),
    },
  ),
  bridgeTool(
    "execute_console_command",
    "Run one console command of the editor, e.g. 'stat fps' or 'r.ScreenPercentage 50', and return what it printed - the escape hatch for operations without a dedicated agen_ tool. While Play-In-Editor runs, it runs in the playing world. Commands that close or crash the editor are blocked; 'py', 'exec', 'set', 'ke' and 'ce' need the same setting as agen_execute_code.",
    {
      command: z.string().describe("The command with its arguments, on one line."),
    },
  ),
  bridgeTool(
    "playmode",
    "Control or query Play-In-Editor: action play|stop|pause|unpause|step|status. play and stop answer {scheduled:true} at once, BEFORE the change happens, so the isPlaying they return is the OLD value. Poll {action:'status'} until isPlaying is what you asked for; the editor can be busy for a few seconds meanwhile, so a failure while polling means retry. pause, unpause and step act at once. Check status instead of asking the user whether the game is running.",
    {
      action: z.enum(["play", "stop", "pause", "unpause", "step", "status"]).describe("Play-In-Editor command."),
    },
  ),
  bridgeTool(
    "set_selection",
    "Select Actors in the level or assets in the Content Browser and bring them into view so the user can SEE what you mean - do this before asking them to review something. Actors by id, label path or label; assets by '/Game/...' path.",
    {
      targets: z.array(z.string()).min(1).describe("Actors and assets to select."),
      ping: z.boolean().optional().describe("Move the level viewport or the Content Browser to them (default true)."),
    },
  ),
  bridgeTool(
    "capture_screenshot",
    "Capture the running game (view 'game'; the level viewport when Play-In-Editor is not running) or the level viewport (view 'scene') to a PNG under .agenunlink/screenshots/ and return its absolute path - then READ that image file to look at it yourself instead of asking the user what things look like.",
    {
      view: z.enum(["game", "scene"]).optional().describe("Which view to capture (default 'game')."),
      width: z.number().int().positive().max(4096).optional().describe("Largest width (default 1280); the picture keeps its proportions."),
      height: z.number().int().positive().max(4096).optional().describe("Largest height (default 720); the picture keeps its proportions."),
    },
  ),
  bridgeTool(
    "run_tests",
    "Run Unreal automation tests. action:'start' with an optional testFilter (the beginning of a test name such as 'Project.Combat'; without it the project's own tests run), then poll {action:'status'} until finished:true, then {action:'report'} for the counts and the failures.",
    {
      action: z.enum(["start", "status", "report"]).describe("Start a run, poll status, or fetch the report."),
      testFilter: z.string().optional().describe("For 'start': only tests whose full name starts with this."),
    },
  ),
  bridgeTool(
    "execute_code",
    "Run a short Python snippet inside the editor (the unreal module is available after 'import unreal') - the LAST RESORT for editor operations no other agen_ tool covers. The value of a last line that is an expression is returned as returnValue, and what print() writes is returned in logs. DISABLED by default: on a 'disabled' error, ask the user to allow it in Window > AgenUnLink > Settings > Code execution, then retry.",
    {
      code: z.string().describe("Python code; end with an expression to return its value."),
    },
  ),
  bridgeTool(
    "graph_build",
    "Build, or build again, the cached graph of the open project: C++ classes (super class, interfaces, properties, which classes their code names), Blueprints (parent, interfaces, components), levels and assets with what they refer to. Reads what is saved on disk. Answers at once; the editor stays usable. Poll agen_graph_status until building is false and hasCache is true. It shows how things are wired, not which function calls which.",
  ),
  bridgeTool(
    "graph_status",
    "The state of the project graph: building (with stage and percent), hasCache, stale (assets or code changed since it was built: build it again if that matters), and how many nodes, edges and systems it has. Read-only.",
  ),
  bridgeTool(
    "graph_query",
    "Ask the project graph how things are wired - what files alone do not show: which Blueprints derive from a class or have a component, which levels and assets use an asset, what a class refers to. Two ways: with entity, that node and its neighbors up to depth steps away; without entity, the whole project filtered by kinds. Returns nodes and typed edges, no file contents. If entity fits several nodes, resolved is false and candidates lists up to 10. ready is false when there is no graph yet: call agen_graph_build first. Read-only.",
    {
      entity: z.string().optional().describe("The node to look at: name, C++ name (AGun), class path, or '/Game/...' path."),
      direction: z.enum(["out", "in", "both"]).optional().describe("'in' = what uses it, 'out' = what it uses (default 'both')."),
      depth: z.number().int().positive().max(4).optional().describe("Steps from the entity (default 1)."),
      kinds: z.array(z.enum(["Class", "Blueprint", "Level", "Asset"])).optional().describe("Only these kinds of nodes."),
      relations: z.array(z.enum(["Inherits", "Implements", "HasField", "Component", "AssetRef", "References"])).optional()
        .describe("Only these edges. HasField = a C++ class has a property of that class; References = code, a Blueprint or a level uses a C++ class; AssetRef = an asset refers to an asset."),
      limit: z.number().int().positive().max(500).optional().describe("Max nodes (default 200)."),
    },
  ),
  bridgeTool(
    "graph_systems",
    "List the systems of the project graph: groups of things that belong together, found per level, plus what levels share and what is in no level. Each has an id, a name, its owner, its main node, up to 14 member names, and needsNaming, which is true while nobody has named it. Read-only.",
  ),
  bridgeTool(
    "graph_name_systems",
    "Give systems of the project graph short names that people understand, such as 'Weapons' or 'Save and load'. Take the ids from agen_graph_systems and name those with needsNaming, from their main node and members. A name stays for as long as the system has the same members, also when the graph is built again.",
    {
      assignments: z.array(z.object({
        id: z.string().describe("The system's id from agen_graph_systems."),
        name: z.string().describe("A short name."),
      })).min(1).describe("Which system gets which name."),
    },
  ),
  bridgeTool(
    "audit_level",
    "Check the open level for what costs performance: heavy meshes, missing LODs, movable lights and meshes, translucent materials, physics, captures, unbuilt lighting and render settings. Returns counts by severity, stats and findings, worst first; each finding has a target, evidence and a recommendation, and where autoFixable is true also fixType and fixValue for agen_apply_fixes. Read-only. Not available during Play-In-Editor.",
    { max: z.number().int().positive().max(1000).optional().describe("Max findings (default 200).") },
  ),
  bridgeTool(
    "audit_assets",
    "Check the project's textures, static meshes and sounds that the open level uses: size, compression, mip streaming, CPU access and loading behavior. The level must have been saved once; it loads the assets, so a large level can take a while. Returns the same kind of findings as agen_audit_level. Read-only.",
    { max: z.number().int().positive().max(1000).optional().describe("Max findings (default 200).") },
  ),
  bridgeTool(
    "perf_start",
    "Record how fast the game runs: frame, game thread, render thread and GPU times, draw calls, triangles and memory over a number of frames. Starts Play-In-Editor if it is not running, and stops it afterwards. Answers at once: poll agen_perf_status until ready is true, then call agen_perf_report. Tell the user before starting, because the game starts on their screen.",
    {
      frames: z.number().int().positive().max(5000).optional().describe("Frames to record (default 300)."),
      enterPlayMode: z.boolean().optional().describe("Start Play-In-Editor if it is not running (default true). With false, recording waits until the user starts it."),
      exitPlayMode: z.boolean().optional().describe("Stop Play-In-Editor when done (default true)."),
    },
  ),
  bridgeTool(
    "perf_status",
    "How far a recording started with agen_perf_start is: armed, playing, framesDone, framesTarget, ready. Read-only.",
  ),
  bridgeTool(
    "perf_report",
    "The result of the last finished recording: minimum, average, 95th percentile and maximum of each counter. partial is true when the game was stopped early. The numbers include the editor itself, so use them to compare before and after a change. Read-only.",
  ),
  bridgeTool(
    "apply_fixes",
    "Apply fixes from agen_audit_level or agen_audit_assets. Tell the user what will change and get their agreement FIRST. Level fixes (target: an Actor) can be undone and are not saved: set_mobility, set_light_mobility, set_capture_every_frame, set_light_shadows, set_shadow_casting, set_max_draw_distance. Asset fixes (target: an asset path) are saved at once and CANNOT be undone: set_mesh_lod_group, set_texture_max_size, set_texture_compression, set_texture_mip_streaming, set_mesh_cpu_access, set_audio_loading_behavior. One fix that fails does not stop the rest; results says what happened to each.",
    {
      fixes: z.array(z.object({
        type: z.string().describe("The finding's fixType."),
        target: z.string().describe("The finding's target."),
        value: z.union([z.string(), z.number(), z.boolean()]).optional().describe("The finding's fixValue; without it the usual value is used."),
      })).min(1).describe("The fixes to apply, in order."),
    },
  ),
];

tools.push(...memoryTools);
