---
name: update-space
description: Say whether the project you are in is up to date with project-gui (BendGUI) - origin's master read from the project's project-gui/ submodule (there is no checkout of this repository on its own), against the commit the project's branch records and the commit its folder holds - and what a lagging project lacks, changing nothing. Moving a project's folder to what its branch records is that project's own update-space; taking origin's newer master is a change of the project's own, on a branch of its own, built, tried and merged by its own skills. Use when the user asks whether project-gui or BendGUI is up to date ("project-gui güncel mi", "BendGUI güncel mi"), or to update it ("project-gui'yi güncelle", "GUI'yi ilerlet").
---

# Is the project up to date with project-gui

project-gui is never run on its own: BendGUI reaches a person only through a
project that has this repository as a submodule at `project-gui/` (Ghost
Engine, and Ghost Todo while it is not paused). There is no checkout of this
repository on its own: its `master` is origin's. So this reads, from the
project you are in, how far that project stands from origin's `master`, and
says so; it changes nothing. Talk to the user in Turkish; commits and code
stay English.

## 0. The word

"Güncel mi?" and "güncelle" both start here. Steps 1 to 3 only read. Taking
origin's newer `master` into a project is that project's own change (step
3 says how), started only on the user's word, and merged there only on
their word to merge.

## 1. Origin's master

In the project's checkout: `git -C project-gui fetch origin`, then `git -C
project-gui log --oneline -1 origin/master`. Without a fetched submodule,
`git ls-remote https://github.com/nurdiloyd/project-gui.git master` says the
same. Nothing is pulled.

## 2. What the project holds

- **Its folder:** `git submodule status project-gui`. A space before the
  commit is the one the branch records; `-` is not fetched; `+` is another
  commit checked out. Bringing the folder to the recorded commit is the
  project's own `update-space` (the engine's: `.claude/skills/update-space/`).
  A `+` whose folder has changes of its own (`git -C project-gui status
  --short`), or that stands on a branch of its own, is someone's BendGUI
  work: say so and leave it.
- **Its branch:** `git ls-tree HEAD project-gui` gives the commit the
  branch records; `git -C project-gui log --oneline --first-parent
  <recorded>..origin/master` is what it lacks. Nothing: it is up to date.

## 3. Tell the user

In a few lines: origin's `master`; the commit the project records and its
folder's; and what it lacks, a merge a line. When it lags, offer to take it,
which is the project's own change, never in its main checkout on master:

1. A branch in a worktree of the project (the engine's `new-worktree`).
2. There, `git -C project-gui fetch origin` and `git -C project-gui
   checkout <origin's master commit>`, then the pointer committed alone in
   the project's style (`build(build): project-gui at <what master brought,
   a few words>`).
3. Built and tried in the app (the engine's `new-version`): BendGUI draws
   every panel and field, so look at what the commits changed.
4. Merged into the project's master by its own `merge-to-master`, on the
   user's word.
