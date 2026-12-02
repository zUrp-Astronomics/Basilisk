#!/usr/bin/env bash
# The trial of apt_update's fallback (.gitea/setup_host.sh, the `indi` and `firmware` jobs of ci.yml) against a
# failing mirror of the Ubuntu archive. Run by .gitea/workflows/trial-apt-repli.yml, once per image and per scenario,
# as root, in the image of the job concerned.
#
# usage: essai.sh <job> <image> <scenario>
#   <job>      test | indi | firmware: the job of ci.yml whose "Tooling…" step is played, read from ci.yml at the
#              time of the trial (not a copy); <image> must be its `container:`.
#   <scenario> sain                       mirror intact: green, without fallback;
#              incoherent                 the archive hosts that the image's sources declare (archive.ubuntu.com,
#                                         security.ubuntu.com…) sent by /etc/hosts to miroir.py, which relays the
#                                         real archive but alters the index of <codename>-updates/main: green,
#                                         through the fallback, and after it no active source targets the archive
#                                         any more, and one more apt-get update passes (Playwright's, the one after
#                                         INDI's PPA);
#              injoignable                those hosts sent to 127.0.0.1, where nothing listens: red (a required
#                                         package does not install);
#              incoherent-sans-instantane incoherent, and snapshot.ubuntu.com unreachable: red, after the fallback.
#
# Before installing what it needs to clone (git, python3, python3-yaml), the workflow saved the initial state of the
# image under /tmp/etat-initial (/var/lib/apt/lists, /etc/hosts, ca-certificates installed or absent): the trial puts
# it back before playing the step. ca-certificates is removed if the image lacked it (ubuntu:24.04 and 26.04):
# without a certificate store, apt_update turns Verify-Peer off for the snapshot, and that condition is what is
# tried. What the prior installation leaves are git, python3 and python3-yaml, already there when the step asks for
# them; the others (gcc, cmake, libindi-dev, Chromium's dependencies…) go through the step's apt.
set -euo pipefail
ICI=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
RACINE=$(cd "$ICI/../.." && pwd)
INITIAL=/tmp/etat-initial
job=$1 image=$2 scenario=$3
TMP=$(mktemp -d)
menage() { local p; p=$(jobs -p); [ -z "$p" ] || kill $p; rm -rf "$TMP"; }
trap menage EXIT
echc() { echo "TRIAL FAILED ($job, $scenario): $*" >&2; exit 1; }

# The real step, read from ci.yml.
python3 - "$RACINE/.gitea/workflows/ci.yml" "$job" "$image" "$TMP" <<'PY'
import shlex, sys, yaml
ci, job, image, tmp = sys.argv[1:]
j = yaml.safe_load(open(ci))['jobs'][job]
if j['container'] != image:
    sys.exit(f'ci.yml: the job {job} runs in {j["container"]}, not in {image}')
etapes = [e for e in j['steps'] if e.get('name', '').startswith('Tooling')]
if len(etapes) != 1 or '${{' in etapes[0]['run']:
    sys.exit(f'ci.yml: the job {job} must have a single "Tooling…" step, without expression')
open(f'{tmp}/etape.sh', 'w').write(etapes[0]['run'])
open(f'{tmp}/etape.env', 'w').write(''.join(f'export {k}={shlex.quote(str(v))}\n' for k, v in etapes[0].get('env', {}).items()))
PY

# The image's apt indexes, as before the prior installation (which does not touch /etc/apt).
rm -rf /var/lib/apt/lists
cp -a "$INITIAL/lists" /var/lib/apt/lists
cat "$INITIAL/hosts" > /etc/hosts
ca_image=$(cat "$INITIAL/ca-certificates")
if [ "$ca_image" = absent ]; then
    dpkg --purge ca-certificates > /dev/null
    rm -rf /etc/ssl/certs
fi
dpkg-query -W -f='${Status}' ca-certificates 2>/dev/null | grep -q 'ok installed' && ca=installed || ca=absent
[ "$ca" = "$ca_image" ] || echc "ca-certificates $ca, while it is $ca_image in the image"
echo "ca-certificates: $ca, as in the image$([ "$ca" = installed ] || echo ', and no /etc/ssl/certs')"

mapfile -t hotes < <(grep -rhoE '[a-z0-9.-]*(archive|security)\.ubuntu\.com' /etc/apt/sources.list /etc/apt/sources.list.d/ 2>/dev/null | sort -u)
[ "${#hotes[@]}" -gt 0 ] || echc "no source of the image targets the archive: nothing to break"
echo "sources of the image that target the archive:"
grep -rlE '(archive|security)\.ubuntu\.com' /etc/apt/sources.list /etc/apt/sources.list.d/ 2>/dev/null | sed 's/^/  /'
echo "diverted hosts: ${hotes[*]}"

# The http proxy apt takes for the archive: the runner injects one (a Proxy-Auto-Detect setting under
# /etc/apt/apt.conf.d/, towards its cache). Through it, the cache resolves the host and /etc/hosts diverts nothing: a
# diverted host therefore goes DIRECT (the only apt configuration the trial adds), and the fake mirror relays through
# that proxy, the path apt would have taken.
P='' D=''
eval "$(apt-config shell P Acquire::http::Proxy D Acquire::http::Proxy-Auto-Detect)"
if [ -z "$P" ] && [ -n "$D" ] && [ -x "$D" ]; then P=$("$D" "http://${hotes[0]}/ubuntu/" || true); fi
case $P in http://*) proxy=${P#http://}; proxy=${proxy%%/*} ;; *) proxy=DIRECT ;; esac
echo "apt's http proxy for the archive: $proxy"

detourne() {
    for h in "$@"; do
        echo "127.0.0.1 $h" >> /etc/hosts
        echo "Acquire::http::Proxy::$h \"DIRECT\";" >> /etc/apt/apt.conf.d/00essai-detournement
    done
}
case $scenario in
    sain) ;;
    incoherent|incoherent-sans-instantane)
        amont=()
        for h in "${hotes[@]}"; do amont+=("$h=$(getent ahostsv4 "$h" | awk 'NR == 1 { print $1 }')"); done
        suite="$(. /etc/os-release && echo "$VERSION_CODENAME")-updates"
        python3 "$ICI/miroir.py" "$suite" "$proxy" "${amont[@]}" > /dev/null 2> "$TMP/miroir.log" &
        for _ in $(seq 50); do (: < /dev/tcp/127.0.0.1/80) 2>/dev/null && break; sleep 0.2; done
        detourne "${hotes[@]}"
        [ "$scenario" = incoherent ] || detourne snapshot.ubuntu.com ;;
    injoignable) detourne "${hotes[@]}" ;;
    *) echc "unknown scenario" ;;
esac

echo "─── Tooling step of the job $job, as in ci.yml ───"
set +e
(cd "$RACINE" && . "$TMP/etape.env" && bash --noprofile --norc -eo pipefail "$TMP/etape.sh") 2>&1 | tee "$TMP/etape.log"
rc=${PIPESTATUS[0]}
set -e
echo "─── end of the step: code $rc ───"

grep -q "image mirror failing" "$TMP/etape.log" && repli=oui || repli=non
echo "fallback: $repli"
if [ -f "$TMP/miroir.log" ]; then cat "$TMP/miroir.log"; fi
case $scenario in
    sain)
        [ "$rc" = 0 ] || echc "red on a sound mirror"
        [ "$repli" = non ] || echc "fallback on a sound mirror" ;;
    incoherent)
        grep -q 'servi altéré' "$TMP/miroir.log" || echc "the fake mirror served no altered index: the failure did not happen"
        grep -q 'Hash Sum mismatch' "$TMP/etape.log" || echc "apt saw no Hash Sum mismatch"
        [ "$repli" = oui ] || echc "no fallback"
        [ "$rc" = 0 ] || echc "red despite the fallback"
        echo "active repositories after the fallback:"
        apt-get indextargets --format '$(URI)' | sed 's|/dists/.*||' | sort -u | sed 's/^/  /'
        if apt-get indextargets --format '$(URI)' | grep -E '(archive|security)\.ubuntu\.com'; then
            echc "an active source still targets the archive after the fallback"
        fi
        apt-get update -qq || echc "the apt-get update after the fallback fails" ;;
    injoignable)
        [ "$rc" != 0 ] || echc "green while the archive is unreachable"
        [ "$repli" = non ] || echc "fallback on an unreachable archive (apt only warns about it)"
        grep -qE "^E: (Unable to locate package|Package '.*' has no installation candidate)" "$TMP/etape.log" \
            || echc "the red does not come from the installation of a required package" ;;
    incoherent-sans-instantane)
        grep -q 'servi altéré' "$TMP/miroir.log" || echc "the fake mirror served no altered index: the failure did not happen"
        [ "$repli" = oui ] || echc "no fallback"
        [ "$rc" != 0 ] || echc "green while the snapshot is unreachable" ;;
esac
echo "TRIAL PASSED ($job, $image, $scenario)"
