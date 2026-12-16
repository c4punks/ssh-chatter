#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BINARY="${BINARY:-${REPO_ROOT}/ssh-chatter}"
DIST_DIR="${DIST_DIR:-${REPO_ROOT}/dist}"
VERSION="${1:-${SSH_CHATTER_VERSION:-dev}}"
VERSION="${VERSION#v}"
PLATFORM="${PLATFORM:-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m)}"
STAGE="ssh-chatter-${VERSION}-${PLATFORM}"

if [[ ! -x "${BINARY}" ]]; then
    printf 'error: no executable found at %s\n' "${BINARY}" >&2
    printf 'build it first with: make PORTABLE=1 ssh-chatter\n' >&2
    exit 1
fi

for required in README.md LICENSE; do
    if [[ ! -f "${REPO_ROOT}/${required}" ]]; then
        printf 'error: missing %s\n' "${REPO_ROOT}/${required}" >&2
        exit 1
    fi
done

mkdir -p "${DIST_DIR}"
rm -rf "${DIST_DIR}/${STAGE}"
rm -f "${DIST_DIR}/${STAGE}.tar.gz" "${DIST_DIR}/${STAGE}.tar.gz.sha256"
mkdir -p "${DIST_DIR}/${STAGE}"
cp "${BINARY}" "${DIST_DIR}/${STAGE}/ssh-chatter"
cp "${REPO_ROOT}/README.md" "${REPO_ROOT}/LICENSE" "${DIST_DIR}/${STAGE}/"

tar -C "${DIST_DIR}" -czf "${DIST_DIR}/${STAGE}.tar.gz" "${STAGE}"
(
    cd "${DIST_DIR}"
    sha256sum "${STAGE}.tar.gz" > "${STAGE}.tar.gz.sha256"
)

printf 'Release archive: %s\n' "${DIST_DIR}/${STAGE}.tar.gz"
printf 'Checksum:        %s\n' "${DIST_DIR}/${STAGE}.tar.gz.sha256"
