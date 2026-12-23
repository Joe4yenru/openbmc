#!/bin/sh
# Create the private key that signs the acme-bmc images. Run once per host.
set -eu

key="${1:-$HOME/.config/acme-bmc/acme-dev.priv}"

if [ -e "$key" ]; then
    echo "$key already exists, keeping it"
    exit 0
fi

umask 077
mkdir -p "$(dirname "$key")"
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:4096 -out "$key"
echo "Created $key. Do not commit it."
