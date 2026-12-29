# OpenX6X00 for the X6200, with my own changes

**Unofficial.** These are personal builds of [OpenX6X00](https://github.com/Guru-RF/OpenX6X00) for the Xiegu X6200:
each official release with the changes in [changes.txt](changes.txt) on top. The OpenX6X00 project does not make, check
or support them. If you are not me, you most likely want the
[official releases](https://github.com/Guru-RF/OpenX6X00/releases/latest). Please don't report problems with these
builds there.

## How it works

- Once a day the workflow [Fork build](.github/workflows/build.yml) looks for a new official release, or a new commit on
  one of my branches. When there is one it builds (about two hours) and makes a [release](../../releases/latest).
- Versions are the official one with a number behind it: `0.3.17.2` is the second build on `0.3.17`. The next official
  version counts as newer than all of those.
- The radio's own updater (Settings > Info, or the web Update page) looks here instead of at the official project, and
  takes only updates signed with this fork's key.
- The source of each build is under its tag. The tag has no history: the official commit it starts from is in its text.
- A change that no longer fits a new official release stops the build with an error that names the branch. The last
  release stays as it is.

## Doing things

- **Add or drop a change:** push a branch made from the official `main`, and add or remove its line in `changes.txt`.
- **Build now:** Actions > Fork build > Run workflow. `test_only` builds without releasing.
- **Build again with nothing changed:** raise `rebuild` in [settings.json](settings.json).
- GitHub stops the daily look after 60 days without activity here; the Actions page has a button to start it again.
- **The key:** `make-update-key.sh` made it. If its file and the secret are both lost, make a new one and write the
  card image to the radio's card once, as for the first install.

This branch holds only the build tools. `main` and the other branches are the official project's and my changes.
