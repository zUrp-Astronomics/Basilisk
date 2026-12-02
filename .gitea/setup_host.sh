#!/usr/bin/env bash
# The host tooling of the CI: gcc, the playwright module and Chromium. Run by the `test` job of
# .gitea/workflows/ci.yml and by the probe .gitea/workflows/probe-test-relevance.yml: one definition, so the two do not
# drift.
#
# A CI script: it runs as root in the catthehacker/ubuntu:act-latest image (apt, writes under /opt). It is not meant
# for a development machine, where `npm install` at the root is enough, with CHROMIUM_PATH or a Chromium under
# /opt/pw-browsers (§ Gotchas of CLAUDE.md).
#
# Everything installs outside $HOME, and that is the point. The probe replays the suite under `env -i` with a blank
# HOME: a Chromium left in Playwright's default cache (~/.cache/ms-playwright) would not be found there. Hence:
#   - the `playwright` module in node_modules/ at the root of the repository (resolved by require() from the test of
#     the page in Chromium, without NODE_PATH, wherever that test is under the root);
#   - Chromium under /opt/pw-browsers, the path that test reads when CHROMIUM_PATH is absent (and env -i removes it).
set -euo pipefail
RACINE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
export DEBIAN_FRONTEND=noninteractive

# apt-get update, and its fallback when the image's mirror returns an error. The mirror (archive.ubuntu.com, over http,
# which the runner routes through its cache, 198.18.0.1:3142) can serve a corrupted index for hours (Hash Sum
# mismatch): every job on that release then dies at apt-get update, before its first test. The fallback points the
# Ubuntu sources at the archive's snapshot of the day before (snapshot.ubuntu.com): a published, frozen state, signed
# with the same key, served over https, outside that cache. It is written to the sources, so the apt-get updates that
# follow (Playwright's, the one after INDI's PPA) read it too.
# Nothing is masked: the update of the snapshot must succeed in turn, and the installation that follows fails if a
# required package is missing. An unreachable host is only a warning for apt (no fallback): the job then fails at the
# installation.
# TLS verification is off for this one host: ubuntu:24.04 and 26.04 have no ca-certificates before their first apt.
# apt's trust does not depend on it, it rests on the signature of the InRelease and the hash of each file, the same as
# on the image's http sources.
# The same function, character for character, is in the `indi` and `firmware` jobs of ci.yml (inline: apt comes there
# before git, hence before the repository): a change to one is a change to the others. The `test` job checks it
# (.gitea/garde_apt_update.sh). The fallback and its negative cases are replayed on the runner, in the three images,
# against a fake mirror whose Release is inconsistent: .gitea/workflows/trial-apt-repli.yml.
apt_update() {
    apt-get update -qq && return
    local veille
    veille=$(date -u -d '1 day ago' +%Y%m%dT%H%M%SZ)
    echo "apt-get update: image mirror failing, Ubuntu sources switched to the snapshot $veille" >&2
    printf '%s\n' 'Types: deb' "URIs: https://snapshot.ubuntu.com/ubuntu/$veille/" \
        "Suites: $(. /etc/os-release && echo "$VERSION_CODENAME $VERSION_CODENAME-updates $VERSION_CODENAME-security")" \
        'Components: main restricted universe multiverse' \
        'Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg' > /etc/apt/sources.list.d/ubuntu.sources
    echo 'Acquire::https::snapshot.ubuntu.com::Verify-Peer "false";' > /etc/apt/apt.conf.d/99instantane
    apt-get update -qq
}

# Before Playwright, which runs its own apt-get update (--with-deps): on a failing mirror, it reads the snapshot.
apt_update
if ! command -v gcc >/dev/null; then
    apt-get install -y -qq gcc libc6-dev >/dev/null
fi
for outil in gcc python3 node npm; do
    command -v "$outil" >/dev/null || { echo "tool missing from the image: $outil" >&2; exit 1; }
done
echo "node $(node --version), npm $(npm --version), $(gcc --version | head -n 1), $(python3 --version)"

cd "$RACINE"
npm install --no-audit --no-fund --no-package-lock
PLAYWRIGHT_BROWSERS_PATH=/opt/pw-browsers npx --no-install playwright install --with-deps chromium

# The test of the page takes the first /opt/pw-browsers/chromium-*/chrome-linux/chrome. The `chrome-linux` layout is
# that of Playwright 1.49.1 (pinned in package.json): if an upgrade changes it, this is where it must break, not in
# the test.
ls /opt/pw-browsers/chromium-*/chrome-linux/chrome
