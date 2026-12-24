# AgenUnLink

> Claude, ChatGPT or Gemini **inside the Unreal Editor**, connected to your open level, so the AI can see your project and work in it.

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue.svg)](LICENSE)
[![Latest release](https://img.shields.io/github/v/release/HardikBasera/AgenUnLink)](https://github.com/HardikBasera/AgenUnLink/releases/latest)
![Platform: Windows 10/11](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)
![Unreal Engine 5.8](https://img.shields.io/badge/Unreal_Engine-5.8-black)

AgenUnLink runs the real **Claude Code**, **Codex** (ChatGPT) or **Antigravity** (Gemini) program in an editor tab and gives it 37 tools for the
live editor. It creates and changes Actors, Blueprints, materials and levels, reads the Output Log and compile errors, plays the game, runs tests
and takes screenshots. Your login, plan and settings of the AI stay as they are.

It is the Unreal edition of [Agen-Link](https://github.com/HardikBasera/Agen-Link) for Unity. This is the first public version: please
[report](https://github.com/HardikBasera/AgenUnLink/issues) what does not work.

<p align="center"><img src="docs/images/chat.png" alt="The chat with a finished request and the list of what changed" width="460"></p>

## Install

You need **Windows 10 or 11** (64-bit), **Unreal Engine 5.8** and an account for one of the AIs. No Visual Studio, no Git.

1. **Open your project** in Unreal.
2. **Paste this line** into the command box at the bottom of the Unreal window, where it says "Enter Console Command", and press Enter:

   ```text
   py import urllib.request as u;import ssl;c=ssl.create_default_context();c.load_verify_locations("../../Content/Certificates/ThirdParty/cacert.pem");exec(u.build_opener(u.HTTPSHandler(context=c)).open("https://raw.githubusercontent.com/HardikBasera/AgenUnLink/main/install.py").read())
   ```

   <img src="docs/images/command-box.png" alt="The command box at the bottom of the Unreal window" width="620">

3. After a few seconds **the AgenUnLink tab opens**, in the project you have open. No restart.

The tab lists what is still missing, each with an **Install** button. After that, open it with the **AgenUnLink** button in the toolbar or
**Window > AgenUnLink**. Do the same in each project where you want it; the programs are installed once per PC.

The menu to the left of the box has to say **Cmd**. If nothing happens, **Output Log** beside it says why.

<details>
<summary>Other ways to install</summary>

- **ZIP:** download it from the [latest release](https://github.com/HardikBasera/AgenUnLink/releases/latest) and unpack it. In Unreal, choose
  **Tools > Execute Python Script...** and pick `install.py` from it. With Unreal closed, double-click `Install AgenUnLink.cmd` and choose the
  project from a list.
- **PowerShell**, with Unreal closed: `irm https://raw.githubusercontent.com/HardikBasera/AgenUnLink/main/install.ps1 | iex`, then choose the
  project from a list.
- **From source**, for C++ projects with Visual Studio: clone this repository into `<your project>\Plugins\AgenUnLink` and build the project.
</details>

### Updates

Once a day AgenUnLink looks for a newer version. A button beside the page tabs then says **Update to AgenUnLink ...**. Click it: the new version is
downloaded, and installed when Unreal closes. It never updates without your click.

**Moving to another Unreal version:** AgenUnLink needs a file made for each main version, such as 5.8. After you open the project in the new
version, use the line from [Install](#install) again. It replaces the old plugin, or tells you when there is no file for that version yet.

## The pages

**Chat.** Say what you want in your own words. Each reply ends with what it changed, and **Undo level changes** takes the level back. Paste or drop
pictures, documents, Actors and assets. You choose how often the AI checks with you:

| Choice | What it does |
|---|---|
| **Ask for approval** (at first) | Looking at things and level changes that Ctrl+Z can undo go ahead. Files, commands, deleting Actors, saving levels, running code and the internet ask first. |
| **Approve for me** | Asks only when an action looks risky. |
| **Full access** | Never asks. Has to be confirmed, and is off again when Unreal restarts. |

<p align="center"><img src="docs/images/approval.png" alt="The chat asks before it creates a file" width="460"></p>

**Terminal.** The full command line of the AI, with everything it can do outside Unreal. Switch the first page between Chat and Terminal in
**Settings > View**.

**Analysis.** Finds what slows the open level and its assets down, fixes it in bulk, and records performance while you play.

<p align="center"><img src="docs/images/analysis.png" alt="The Analysis page with findings and an Apply fixes button" width="620"></p>

**Neuron.** A map of your levels, C++ classes, Blueprints and assets, grouped into systems. The AI reads it too, so it need not search your project
again each time. It shows what is saved on disk: save, then click **Rebuild**.

<p align="center"><img src="docs/images/neuron.png" alt="The Neuron page with a map of a project" width="620"></p>

**History.** Earlier conversations about this project, with search and Resume. For ChatGPT and Gemini it lists when you talked, not what was said.

**GitHub.** Sign in through your browser, link or create a repository, commit and push the whole project, with Git LFS for large assets.

**Settings.** The AI, the port, paths, and whether the AI may run Python in the editor (off).

## What it downloads

Only when you click **Install**, and only from the makers:

| Program | From | About |
|---|---|---|
| Node.js, if you have no version 20 or newer | nodejs.org, checked against a checksum | 41 MB |
| Claude | Anthropic | 315 MB |
| ChatGPT (Codex) | OpenAI | 202 MB |
| Gemini (Antigravity) | Google | 300 MB |
| GitHub CLI, only for the GitHub page | winget | 15 MB |

The daily version check reads public files of these makers and of this repository. Nothing about you or your project is sent.

## Good to know

- Level changes are never saved for you. Changes to assets are saved at once and cannot be undone with Ctrl+Z. Keep your project in version control.
- Antigravity's terminal has one settings file for the whole PC. With two projects open, it has the Unreal tools only in the project whose
  session started last. Claude and Codex work in both.
- The bridge between editor and AI listens on `127.0.0.1` only and needs a token that is new for each start. More in [SECURITY.md](SECURITY.md).

## Troubleshooting

- **"This project is open in Unreal"**: that way to install needs Unreal closed. Use the line for the command box, or close the editor.
- **The chat stopped**: click **Restart**. The conversation is kept.
- **An install failed**: click **Details** in the list to read why, or use the **Download page** button.
- **An AI is installed but not found**: set its path in **Settings**.
- **The port is taken**: choose another one in **Settings**, then restart the bridge and the session.

## Remove

Close Unreal and delete `Plugins\AgenUnLink` in the project. Its own data is in `.agenunlink` and `Saved\AgenUnLink` in the project and in
`%LOCALAPPDATA%\AgenUnLink`. It also adds `AGENTS.md`, `CLAUDE.md` and `GEMINI.md` to the project: notes that the AIs share.

## License

[Apache License 2.0](LICENSE). Copyright 2026 Hardik Basera. Parts by others: [NOTICE](NOTICE). Changes: [CHANGELOG.md](CHANGELOG.md).

AgenUnLink is not made or endorsed by Epic Games, Anthropic, OpenAI or Google. Unreal and Unreal Engine are trademarks of Epic Games, Inc.
