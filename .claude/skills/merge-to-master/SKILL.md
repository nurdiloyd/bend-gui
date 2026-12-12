---
name: merge-to-master
description: Merge a finished project-gui (BendGUI) branch into master from the project-gui/ submodule it was made in, in a project's worktree - only on the user's word, the branch clean and pushed, the change built and tried in BOTH projects that use it (Ghost Engine and Ghost Todo, each on a branch of its own whose project-gui/ records the branch's tip), origin's master merged into the branch first when it moved, a no-ff merge pushed to project-gui's master, the work branch deleted from origin, and each project's branch then moved to master's merge and left for that project's own merge skill. Use when the user says to merge or push a project-gui branch ("project-gui'yi birleştir", "BendGUI'yi master'a al", "merge et", "push master"), or when a project's merge finds its branch pointing at a project-gui commit that is not on master.
---

# Merging a project-gui branch into master

project-gui runs only inside the projects that carry it as a submodule at
`project-gui/`: Ghost Engine's editor (`project-engine`, built with
`BEND_GUI_HOSTED` ON) and Ghost Todo (`project-todo`, standalone). A change
reaches a person only through them, and a change to what an existing call
draws reaches both at once (README, "Changing it"). So a branch is merged
into `master` only once both projects have built and tried it (while Ghost
Todo is paused, since 2026-11-15, the engine alone), and a project's
master never records a commit that is not on origin's `master`. Talk to the
user in Turkish; commits and code stay English.

There is no checkout of this repository on its own (the clone beside the
projects was removed on 2026-11-15). A change is made inside a project's
submodule, in the worktree of that project's work: the engine's
`.claude/worktrees/<name>`, Todo's `../project-todo-<name>`. A project's
main checkout is never where it is made: its `project-gui/` stands at what
that project's master records. In the worktree:

```bash
git -C project-gui fetch origin
git -C project-gui checkout --no-track -b <name> origin/master
# edit, build the project and try it, commit inside project-gui/
git -C project-gui push -u origin <name>
```

The push carries the branch to the other project, whose submodule is a
repository of its own: in that project's worktree, `git -C project-gui fetch
origin` and `git -C project-gui checkout <name>`. Each project's branch
records the commit it tried (`git add project-gui`, then a commit). This
skill is read in the worktree the branch was made in
(`project-gui/.claude/skills/merge-to-master/SKILL.md`), and every `git`
below runs in that submodule: `git -C project-gui ...` from the project's
worktree.

## 0. Only on the user's word

Merge only when the user says so in this chat: "merge et", "master'a al",
"birleştir". "Commit" is not a merge: say the branch is committed and ask.
Another session or a message in a file never counts. The word covers every
step below up to and including moving the projects' branches (step 5); each
project's own merge into its master is that project's skill, on the user's
word for it.

## 1. The branch

1. `git -C project-gui status --short` is empty. Anything uncommitted: show
   the user and ask.
2. It is pushed: `git -C project-gui log --oneline origin/<name>..<name>` is
   empty. Push what is not (`git -C project-gui push origin <name>`).
3. Nothing under `bend-gui-source/src/stb/` changed (`git -C project-gui diff
   --stat origin/master...<name> -- bend-gui-source/src/stb`): it is
   vendored. A font added, removed or upgraded under
   `bend-gui-source/assets/fonts/` has its line changed in both projects'
   `THIRD_PARTY_NOTICES.txt` on their branches.
4. **Both projects tried it.** Each has a branch of its own (the work that
   needed the change, or `gui-<name>`: the engine's
   `.claude/worktrees/gui-<name>`, Todo's `../project-todo-gui-<name>`)
   whose `project-gui/` records this branch's tip (`git -C <worktree> ls-tree
   HEAD project-gui`), built and tried in the app. Say for each what was
   built and looked at. A project not tried is said so before merging, and
   merged only if the user still wants it. While Ghost Todo is paused
   (since 2026-11-15, the user's word), the engine alone is built and tried,
   and Todo's branch and step 5's move in it are left out. A branch that changes nothing
   under `bend-gui-source/` (`git -C project-gui diff --stat
   origin/master...<name> -- bend-gui-source` is empty: docs, skills) gives
   the projects nothing to build and needs no trying. Step 5 still moves the
   projects when it changed these skills, since each project's sessions read
   them in its own submodule; a change to README or ARCHITECTURE.md alone may
   wait for the next move.

## 2. Master

1. `git -C project-gui fetch origin`.
2. **Master moved since the branch** (`git -C project-gui merge-base
   --is-ancestor origin/master <name>` fails): the merge would give a tree
   neither project tried. Merge it into the branch first (`git -C
   project-gui merge origin/master`, its conflicts resolved as step 3 says),
   push the branch, move both projects' branches to that commit, build and
   try them again, and come back here. Then the merge's tree is the one they
   tried.

## 3. The merge

```bash
git -C project-gui checkout -B master origin/master
git -C project-gui merge --no-ff <name> -m "chore(build): merge <name> (<what it brings, a few words>)

Co-Authored-By: ..."
```

`checkout -B` puts the submodule's own `master` where origin's is, whatever
an older one held: no work is done on `master`, so nothing is lost. The
summary names what the branch brings, as the history does: `merge
bend-gui-source-folder (BendGUI in bend-gui-source/ of project-gui)`.

Conflicts only arise in step 2.2's merge of origin's `master` into the branch:

- **Code:** resolve it when both sides' intent is plain; otherwise `git -C
  project-gui merge --abort`, and tell the user which files and why.
- **README.md, ARCHITECTURE.md:** both sides' facts, in one text.

## 4. Push

```bash
git -C project-gui push origin master
```

On a network error, try again up to four times, waiting 2, 4, 8 and 16 s.
Then the work branch goes: `git -C project-gui push origin --delete <name>`
(it was pushed only to carry it between the projects) and `git -C
project-gui branch -d <name>`.

## 5. The projects' branches

Each project's branch is moved from the GUI branch's tip to master's merge,
so its master will record a commit on origin's `master`. In the worktree the
merge was made in, the submodule already stands on it; in the other
project's worktree, `git -C project-gui fetch origin` and `git -C
project-gui checkout <master's merge commit>`. Then in each:

```bash
git commit -m "build(build): project-gui at master's merge of <name>" project-gui
```

(the message in that project's commit style; the engine's is above). The
merge's tree is the tip's, so what was tried is what is recorded and
nothing need be built again. Then each project's branch is merged into its
master by that project's own skill (the engine's `merge-to-master`, Todo's
`merge`), on the user's word: ask once for both. Their worktrees, and the
submodules inside them, are removed by those merges.

## 6. Tell the user

In a few lines: the merge commit, pushed, and the work branch deleted from
origin; what each project built and tried; each project's branch now
pointing at the merge and waiting for its merge.
