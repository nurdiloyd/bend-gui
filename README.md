# BendGUI

An immediate mode GUI on OpenGL 3.3 and GLFW: panels and buttons with smooth
rounded corners, text fields (one line, or wrapping and growing with their
text), scroll views, layers, clipping, a font atlas from stb_truetype, and
native window hooks on Windows (a dark caption, an app's own title bar) and
macOS. See [bend-gui-source/ARCHITECTURE.md](bend-gui-source/ARCHITECTURE.md).

BendGUI is open source under the [MIT License](LICENSE); the fonts and stb
headers it carries are under their own licenses, in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

How work on it is done — its rules, decisions, skills and status — is
`docs/workflow.html`.

The library is in `bend-gui-source/`. This repository is used as a git
submodule at `project-gui/`, the library added from
`project-gui/bend-gui-source/`, by:

- [Ghost Engine](https://github.com/nurdiloyd/ghost-engine)'s editor, with
  `BEND_GUI_HOSTED ON`: compiled into the editor against the engine runtime's
  GLFW and GL table.
- Ghost Todo (not public), standalone: a static library linking the app's own
  GLFW and glad. Paused since 2026-11-15: while it is, a change is built and
  tried in the engine alone.

`bend-gui-source/CMakeLists.txt` says what each mode needs from the application.

## Changing it

There is no checkout of this repository on its own. A change is made inside
a project's `project-gui/` submodule, in the worktree of that project's work
(never in a project's main checkout): a branch there from origin's `master`
(`git -C project-gui checkout --no-track -b <name> origin/master`), committed
there and pushed to origin, which is how the other project's submodule takes
it (`git -C project-gui fetch origin`, `git -C project-gui checkout <name>`).
A project records the commit with `git add project-gui` and a commit of its
own. Build and try BOTH projects before a change lands on `master`: one may
draw with what the other never touches. While Ghost Todo is paused, the
engine alone.

The `merge-to-master` skill (`.claude/skills/merge-to-master/SKILL.md`)
merges a branch into `master` from the submodule it was made in, once both
projects have built and tried it, then moves their branches to the merge.
The `update-space` skill (`.claude/skills/update-space/SKILL.md`) says, from
the project you are in, how far its submodule is behind origin's `master`,
changing nothing; a project is moved to it on a branch of its own, merged by
that project's merge skill. A Claude Code session in either project reads
them in its `project-gui/` and lists them as `project-gui:merge-to-master`
and `project-gui:update-space`.

- Allman braces, braces on every block, full names (the projects' rules.md).
- Commits: `type(scope): imperative summary`, the same in project-engine,
  project-gui and project-sands. Types: feat, fix, refactor, style, test,
  docs, build, chore. Scopes: gui (BendGUI itself), build, docs. A merge
  into `master` is `chore(build): merge <branch> (<what it brings>)`. The
  body says why, and how the change was verified. Never repeat a message;
  amend or squash instead.
- Plans: the same shape as project-engine's and project-sands' (the
  engine's CLAUDE.md, "Plans"). A BendGUI change is planned in the plan of
  the project whose work needs it; a change that takes more than one
  session on its own gets `.claude/plans/<name>.md` here, in that shape: a
  two-sentence `**Status:**` below the title, Goal, Decisions, Milestones,
  Acceptance, and a `## Log` at the bottom.
- Additions are cheap; a change to what an existing call draws or answers
  reaches both projects at once.
- `bend-gui-source/src/stb/` is vendored (stb_truetype, stb_image): not edited.
- The fonts in `bend-gui-source/assets/fonts/` ship inside both projects: a font added,
  removed or upgraded changes their THIRD_PARTY_NOTICES.txt too.
