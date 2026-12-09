#!/usr/bin/env bash
# Public-safety scan for HLIB (always public, proprietary license).
# Checks: forbidden private strings, absolute home paths, secret/key patterns,
# secret file extensions, oversized files, and HLIB independence from XIME/applications.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

FAIL=0
MAX_BYTES=$((5 * 1024 * 1024))

EXCLUDES=(
  --exclude-dir=.git
  --exclude-dir=build
  --exclude-dir=build-*
  --exclude-dir=.gradle
  --exclude-dir=.cxx
  --exclude-dir=bin
  --exclude-dir=obj
  --exclude-dir=target
  --exclude-dir=.remo
  --exclude=check-public-safe.sh
)

echo "=== HLIB public-safety scan ($ROOT) ==="

# 1. Forbidden private identifiers & internal hosts
FORBIDDEN_PATTERN='Sarah|Serpher|Elarion|xeoris\.com|juanRouterKey|SpotifyYouTubeMatcher|SmartLyricsRetriever|HENGINE-old'
if grep -rnEi "$FORBIDDEN_PATTERN" "${EXCLUDES[@]}" .; then
  echo "FAIL: forbidden private string detected." >&2
  FAIL=1
else
  echo "OK: no forbidden private strings."
fi

# 2. Absolute home / user paths
HOME_PATH_PATTERN='(/home/[a-zA-Z0-9._-]+|/Users/[a-zA-Z0-9._-]+|[A-Za-z]:\\Users\\)'
if grep -rnE "$HOME_PATH_PATTERN" "${EXCLUDES[@]}" .; then
  echo "FAIL: absolute home path detected." >&2
  FAIL=1
else
  echo "OK: no absolute home paths."
fi

# 3. Secret / private key / token patterns
SECRET_PATTERN='BEGIN (RSA |EC |DSA |OPENSSH |PGP )?PRIVATE KEY|ghp_[A-Za-z0-9]{20,}|gho_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|AKIA[0-9A-Z]{16}|sk-[A-Za-z0-9]{20,}'
if grep -rnE "$SECRET_PATTERN" "${EXCLUDES[@]}" .; then
  echo "FAIL: potential secret or private key detected." >&2
  FAIL=1
else
  echo "OK: no secret or private key patterns."
fi

# 4. Forbidden secret file names
SECRET_FILES="$(find . \
  \( -name '.git' -o -name 'build' -o -name 'build-*' -o -name 'target' -o -name 'bin' -o -name 'obj' -o -name '.remo' \) -prune -o \
  -type f \( -name '.env' -o -name '.env.*' -o -name '*.keystore' -o -name '*.jks' -o -name '*.p12' -o -name '*.pfx' -o -name '*.pem' -o -name '*.key' \) -print)"
if [ -n "$SECRET_FILES" ]; then
  echo "FAIL: secret/keystore file present:" >&2
  echo "$SECRET_FILES" >&2
  FAIL=1
else
  echo "OK: no secret or keystore files."
fi

# 5. Oversized files (> 5 MiB)
LARGE_FILES="$(find . \
  \( -name '.git' -o -name 'build' -o -name 'build-*' -o -name 'target' -o -name 'bin' -o -name 'obj' -o -name '.remo' \) -prune -o \
  -type f -size "+${MAX_BYTES}c" -print)"
if [ -n "$LARGE_FILES" ]; then
  echo "FAIL: file exceeds 5 MiB limit:" >&2
  echo "$LARGE_FILES" >&2
  FAIL=1
else
  echo "OK: no files exceed 5 MiB."
fi

# 6. Independence check: HLIB must not depend on XIME or applications/
INDEP_PATTERN='\bXIME\b|applications/'
if grep -rnE "$INDEP_PATTERN" "${EXCLUDES[@]}" .; then
  echo "FAIL: forbidden dependency on XIME or applications/ detected." >&2
  FAIL=1
else
  echo "OK: HLIB independence check passed."
fi

if [ "$FAIL" -ne 0 ]; then
  echo "=== SCAN FAILED ===" >&2
  exit 1
fi

echo "=== SCAN PASSED ==="
