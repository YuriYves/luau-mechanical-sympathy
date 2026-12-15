#!/usr/bin/env bash
# Regenerates data/flags.json from Roblox's public client settings, then rebuilds lms.
# usage: ./update_flags.sh [STUDIO_DUMP]
# STUDIO_DUMP: the output of `lms flags --studio-script` run in the Studio command bar, saved to a file.
# Values read in Studio win over the endpoint and are kept until a newer dump replaces them.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
LMS="$HERE/build/lms"
[ -x "$LMS" ] || [ -x "$LMS.exe" ] || bash "$HERE/build.sh"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
curl -fsS https://clientsettingscdn.roblox.com/v2/settings/application/PCStudioApp -o "$TMP/settings.json"
VERSION="$(curl -fsS https://clientsettingscdn.roblox.com/v2/client-version/WindowsStudio64 |
  sed -n 's/.*"version":"\([^"]*\)".*/\1/p')"
ARGS=(--endpoint "$TMP/settings.json" --studio-version "$VERSION")
[ $# -ge 1 ] && ARGS+=(--studio "$1")
"$LMS" flags --update "${ARGS[@]}" > "$TMP/flags.json"
mv "$TMP/flags.json" "$HERE/data/flags.json"
bash "$HERE/build.sh"
