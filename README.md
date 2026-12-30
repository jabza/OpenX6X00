# OpenX6X00 for the X6200, with my own changes

**Unofficial.** These are personal builds of [OpenX6X00](https://github.com/Guru-RF/OpenX6X00) for the Xiegu X6200:
each official release with the changes in [changes.txt](changes.txt) on top. The OpenX6X00 project does not make, check
or support them. If you are not me, you most likely want the
[official releases](https://github.com/Guru-RF/OpenX6X00/releases/latest). Please don't report problems with these
builds there.

## How it works

- Once a day the workflow [Fork build](.github/workflows/build.yml) looks for a new official release, or a new
  commit on one of my branches. When there is one it builds (about two hours) and makes a
  [release](../../releases/latest); when there is none the look ends after some seconds and nothing is built. (GitHub
  cannot start a fork's workflow when the official project releases, so it has to ask.)
- Versions are the official one with a number behind it: `0.3.17.2` is a later build on `0.3.17` than `0.3.17.1`. A
  number is used up by a build that fails while publishing, so they can skip. The next official version counts as
  newer than all of those.
- The radio's own updater (Settings > Info, or the web Update page) looks here instead of at the official project, and
  takes only updates signed with this fork's key (the official updater's own switch aside: a file
  `/mnt/update/allow-unsigned` on the card turns the check off). The key is in one job of the workflow, which runs
  none of the official project's code; the signed update is then checked with the radio's updater code in a job
  that has no key.
- The source of each build is under its tag. The tag has no history: the official commit it starts from is in its text.
- A change that no longer fits a new official release stops the build with an error that names the branch. The last
  release stays as it is. Rebase the branch onto the official `main` and push it again: merging `main` into it does
  not help, merge commits are left out.

## Doing things

- **Add or drop a change:** push a branch made from the official `main`, and add or remove its line in `changes.txt`.
- **Build now:** Actions > Fork build > Run workflow. `test_only` builds without releasing; don't install a test
  build's image, it carries the number of the next real build, which the radio would then not see as newer.
- **Take a release back:** first take its change out (its line in `changes.txt`, or a fix on its branch), then delete
  the release. Deleting alone has the next daily look publish the same again under the next number.
- **Pictures of a change:** Actions > Screenshots builds a branch for the PC and saves pictures of its screens in any
  theme. It releases nothing.
- **Build again with nothing changed:** raise `rebuild` in [settings.json](settings.json).
- **Build on the official `main`, before the next official release:** put the commit to build on in `commit` in
  [settings.json](settings.json) (all 40 digits), with the branches rebased onto it. It counts until an official release
  has that commit; the builds are then on the releases again, and the line can go.
- GitHub stops the daily look after 60 days without activity here; the Actions page has a button to start it again.
- **The key:** `make-update-key.sh` made it; its file is in `~/.config/openx6x00-fork` on the computer it ran on. The
  builds need only the secret. A new key (`make-update-key.sh --new`, when the file and the secret are both lost) cuts
  off the radios that have the old one: write the card image to the radio's card once, as for the first install.

This branch holds only the build tools. `main` and the other branches are the official project's and my changes.
