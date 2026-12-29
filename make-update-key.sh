#!/usr/bin/env bash
# Once, on your own computer: makes the key this fork's updates are signed with, gives the private half to GitHub as
# the secret FORK_UPDATE_KEY, puts the public half in update.pub (the radio checks updates with it), and starts the
# first build. The private key is never shown. Keep its file: radios running this fork only take updates signed with it.
# With no key file here while GitHub has the secret already (another computer made it), it stops: a new key would cut
# off those radios. --new makes one all the same.
set -euo pipefail
cd "$(dirname "$0")"
repo=jabza/OpenX6X00
dir="$HOME/.config/openx6x00-fork"
key="$dir/update-key.pem"
gh auth status > /dev/null 2>&1 || { echo "Log in to GitHub first: gh auth login"; exit 1; }
if [ -e "$key" ]; then
    echo "Using the key you already have: $key"
else
    if [ "${1:-}" != --new ] && gh secret list -R "$repo" --json name -q '.[].name' | grep -qx FORK_UPDATE_KEY; then
        echo "GitHub has a key already, and its file is not on this computer ($key)."
        echo "Builds go on working without the file. A new key cuts off radios that have the old one: --new to make it."
        exit 1
    fi
    mkdir -p "$dir"
    (umask 077 && openssl ecparam -name prime256v1 -genkey -noout -out "$key")
    echo "Made a new key: $key"
fi
openssl ec -in "$key" -pubout 2> /dev/null | tr -d '\r' > update.pub
gh secret set FORK_UPDATE_KEY -R "$repo" < "$key"
git add update.pub
if ! git diff --cached --quiet; then
    git commit -q -m "The public half of this fork's update key"
fi
git -c credential.helper= -c credential.helper='!gh auth git-credential' push -q origin fork-builds
gh workflow run build.yml -R "$repo" --ref fork-builds
echo "Done. The first build takes about two hours: https://github.com/$repo/actions"
