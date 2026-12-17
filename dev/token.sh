#!/usr/bin/env bash
# Prints a signed access token for a local test account. Development only: the key
# is generated on this machine and only the dev server trusts it.
set -euo pipefail
# Callers may disable Git Bash path conversion for docker; openssl needs it.
unset MSYS_NO_PATHCONV

DEV_DIR="$(cd "$(dirname "$0")" && pwd)"
PRIVATE_KEY="$DEV_DIR/.keys/dev-private.pem"
PUBLIC_KEY="$DEV_DIR/.keys/public/dev-public.pem"

if [ ! -f "$PRIVATE_KEY" ] || [ ! -f "$PUBLIC_KEY" ]; then
    mkdir -p "$DEV_DIR/.keys/public"
    (umask 077 && openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$PRIVATE_KEY" 2>/dev/null)
    openssl pkey -in "$PRIVATE_KEY" -pubout -out "$PUBLIC_KEY"
fi
if [ "${1:-}" = "--keys-only" ]; then
    exit 0
fi

name="${1:-}"
if ! printf '%s' "$name" | grep -Eq '^[a-z][a-z0-9-]{0,30}$'; then
    echo "usage: dev/token.sh <name>   (lowercase letters, digits, hyphens)" >&2
    exit 2
fi

base64url() { openssl base64 -A | tr '+/' '-_' | tr -d '='; }

first="$(printf '%s' "$name" | cut -c1 | tr '[:lower:]' '[:upper:]')"
display="$first$(printf '%s' "$name" | cut -c2-)"
expiry=$(( $(date +%s) + 12 * 60 * 60 ))
header="$(printf '{"alg":"RS256","typ":"JWT"}' | base64url)"
payload="$(printf '{"iss":"https://dev.connect-board.invalid","aud":"connect-board-dev","sub":"dev-%s","email":"%s@example.com","email_verified":true,"name":"%s","exp":%s}' \
    "$name" "$name" "$display" "$expiry" | base64url)"
signature="$(printf '%s.%s' "$header" "$payload" | openssl dgst -sha256 -sign "$PRIVATE_KEY" -binary | base64url)"
printf '%s.%s.%s\n' "$header" "$payload" "$signature"
