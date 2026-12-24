# Security

AgenUnLink lets an AI work in your editor. This is how it is kept in bounds.

- **Only this computer.** The editor listens on 127.0.0.1 only. Every request needs a random token that is made new for each start of the editor.
  Requests for another project are refused.
- **Running code is off.** The AI can run Python in the editor only after you allow it in Settings. Its
  editor tools cannot switch that on. The switch is stored in the project's `Saved\Config` folder, so an AI that you let edit files could change it
  there for the next start of the editor.
- **The chat asks first.** As installed, it asks before it edits files, deletes Actors or runs commands, and before it looks at anything outside
  your project. Level changes that Ctrl+Z can undo go ahead. "Approve for me" asks only when an action looks risky. "Full access" never asks; it
  has to be confirmed and is off again after a restart. In the terminal, the rules of the AI's own program apply.
- **C++ runs too.** Code that the AI writes for your project can be compiled into the open editor without another question. Read it before you
  approve it.
- **Projects by others.** The AI's own settings in a project, such as hooks in its `.claude` folder, apply when a session starts there. As with
  any Unreal project, whose plugins run when you open it: open only projects you trust.
- **Passwords.** You sign in on the AI's or GitHub's own page. AgenUnLink never sees a password.
- **What goes to the internet.** Your messages and what the AI reads go to the maker of the AI you chose, under its terms. Once a day AgenUnLink
  looks up the newest versions of the AI programs and of itself in public files; nothing about you or the project is sent. Installs come from the
  makers' own addresses, only when you click Install or Update. AgenUnLink's own update comes from this repository's releases, is checked
  against GitHub's checksum, and also needs your click.

## Worth remembering

An AI can be misled by text it reads, for example in a file or a web page. Keep the project in version control, read what it asks, and be careful
with "Full access" and with running code.

## Report a problem

Please report a weakness privately, through "Report a vulnerability" on the Security page of the GitHub repository, not in a public issue.
