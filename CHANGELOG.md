# Changelog

## 0.1.4 (2026-12-24)

- Ready for more Unreal versions: a release can hold one file for each, and the update button, the command box line and the PowerShell
  installer take the one that fits. The update button only appears when there is a file for your Unreal version.
- A project that you move to another Unreal version brings along the old plugin, which can't run there. The line now replaces it.

## 0.1.3 (2026-12-24)

- Install from inside Unreal: open your project, paste one line into the command box at the bottom, and the AgenUnLink tab opens. No restart, no
  PowerShell, no choosing of a project.

## 0.1.2 (2026-12-24)

- "Approve for me" with ChatGPT now asks about every command that Codex wants approved. In 0.1.1 some commands that look like a
  search still went ahead, also outside the project.

## 0.1.1 (2026-12-24)

Safer approvals in the chat:

- A path on another computer now asks before anything looks at it. Before, Windows could already sign in to that computer.
- "Approve for me" with ChatGPT let some commands through that look like a search but can start a program. They ask now.
- "Allow for this chat" on moving, copying, replacing or deleting an asset now covers only that asset.

## 0.1.0 (2026-12-24)

The first public version, for Unreal Engine 5.8 on Windows. It has the functions of Agen-Link 0.5.2 for Unity, in the form that suits Unreal.

- Chat with Claude, ChatGPT or Gemini, with approvals, attachments and undo of level changes.
- Terminal with the full command line of Claude Code, Codex or Antigravity.
- 37 tools for the live editor.
- Analysis, Neuron, History and GitHub pages.
- One-line install, one-click install of the programs it needs, one-click updates.
