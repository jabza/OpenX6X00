# OpenX6X00 for the X6200, with my own changes

**Unofficial.** These are personal builds of [OpenX6X00](https://github.com/Guru-RF/OpenX6X00) for the Xiegu X6200:
a fixed point of the official project with the changes in [changes.txt](changes.txt) on top. The OpenX6X00 project does not make, check
or support them. If you are not me, you most likely want the
[official releases](https://github.com/Guru-RF/OpenX6X00/releases/latest). Please don't report problems with these
builds there.

## How it works

- Nothing runs by itself. The workflow [Fork build](.github/workflows/build.yml) is started by hand; when a branch has
  changed since the last release it builds (about an hour) and makes a [release](../../releases/latest).
- The base is the official commit in [settings.json](settings.json) and stays there. New official releases and commits
  are not looked at: what I want of them I pick (see below).
- Versions are the official one with a number behind it: `0.3.17.2` is a later build on `0.3.17` than `0.3.17.1`. A
  number is used up by a build that fails while publishing, so they can skip. The first three
  numbers are those of the base.
- The radio's own updater (Settings > Info, or the web Update page) looks here instead of at the official project, and
  takes only updates signed with this fork's key (the official updater's own switch aside: a file
  `/mnt/update/allow-unsigned` on the card turns the check off). The key is in one job of the workflow, which runs
  none of the official project's code; the signed update is then checked with the radio's updater code in a job
  that has no key.
- The source of each build is under its tag. The tag has no history: the official commit it starts from is in its text.
- A change that does not fit on the base and the changes before it stops the build with an error that names the branch.
  The last release stays as it is. Merge commits in a branch are left out.

## Doing things

- **Add or drop a change:** push a branch made from the base commit, and add or remove its line in `changes.txt`.
- **Take something from the official project:** `git cherry-pick -x` its commits onto one of the branches in
  [changes.txt](changes.txt), and build.
- **Move the whole base:** put another commit of the official `main` in `commit` in [settings.json](settings.json) (all
  40 digits), with the branches rebased onto it. A change the new base has already is skipped.
- **Build now:** Actions > Fork build > Run workflow. `test_only` builds without releasing; don't install a test
  build's image, it carries the number of the next real build, which the radio would then not see as newer.
- **Take a release back:** first take its change out (its line in `changes.txt`, or a fix on its branch), then delete
  the release. Deleting alone has the next build publish the same again under the next number.
- **Pictures of a change:** Actions > Screenshots builds a branch for the PC and saves pictures of its screens in any
  theme. It releases nothing.
- **Build again with nothing changed:** raise `rebuild` in [settings.json](settings.json).
- **The key:** `make-update-key.sh` made it; its file is in `~/.config/openx6x00-fork` on the computer it ran on. The
  builds need only the secret. A new key (`make-update-key.sh --new`, when the file and the secret are both lost) cuts
  off the radios that have the old one: write the card image to the radio's card once, as for the first install.

This branch holds only the build tools. `main` and the other branches are the official project's and my changes.
