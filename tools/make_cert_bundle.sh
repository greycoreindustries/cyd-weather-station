#!/usr/bin/env bash
# Regenerates data/cert/x509_crt_bundle.bin from Mozilla's CA list (via curl.se).
# Needs: python3 with the `cryptography` package (pip install cryptography).
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
curl -sSfL -o "$tmp/cacert.pem" https://curl.se/ca/cacert.pem
( cd "$tmp" && python3 "$OLDPWD/gen_crt_bundle.py" -i cacert.pem )
cp "$tmp/x509_crt_bundle" ../data/cert/x509_crt_bundle.bin
rm -rf "$tmp"
echo "Wrote data/cert/x509_crt_bundle.bin"
python3 ./gen_cert_bundle_h.py
