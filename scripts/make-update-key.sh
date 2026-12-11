#!/bin/bash
# Skapar nyckeln som signerar Slitages uppdateringar. Kör det en gång.
#
#   ./scripts/make-update-key.sh
#
# Den privata nyckeln sparas utanför projektet och får aldrig delas eller läggas i git.
# Den publika nyckeln skrivs till Source/update/UpdateKey.h och byggs in i pluginet.
# Pluginet installerar bara uppdateringar som är signerade med den privata nyckeln.
# Finns nyckeln redan skrivs bara UpdateKey.h om från den.

set -euo pipefail
cd "$(dirname "$0")/.."

KEY_DIR="$HOME/Library/Application Support/Slitage Release"
KEY="$KEY_DIR/update-signing-key.pem"

if [ -f "$KEY" ]; then
    echo "Nyckeln finns redan: $KEY"
else
    mkdir -p "$KEY_DIR"
    chmod 700 "$KEY_DIR"
    (umask 077 && openssl ecparam -name prime256v1 -genkey -noout -out "$KEY")
    echo "Skapade en ny nyckel: $KEY"
    echo "Gör en säkerhetskopia av den. Utan den går det inte att skicka ut uppdateringar via knappen i pluginet."
fi

# The public key as an X9.63 point (65 bytes: 04 | X | Y), the last 65 bytes of the DER form
HEX=$(openssl ec -in "$KEY" -pubout -outform DER 2>/dev/null | tail -c 65 | xxd -p | tr -d '\n')

if [ "${#HEX}" -ne 130 ] || [ "${HEX:0:2}" != "04" ]; then
    echo "Kunde inte läsa den publika nyckeln ur $KEY" >&2
    exit 1
fi

python3 - "$HEX" > Source/update/UpdateKey.h <<'EOF'
import sys
data = bytes.fromhex(sys.argv[1])
lines = []
for i in range(0, len(data), 13):
    lines.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 13]))
print("""#pragma once

// The public half of the key that signs Slitage updates (ECDSA P-256, X9.63 uncompressed point).
// Written by scripts/make-update-key.sh. The private half never leaves the developer's Mac, and
// the plug-in only installs an update whose slitage-update.json is signed with it.

#include <array>
#include <cstdint>

namespace slitage::update
{
inline constexpr std::array<std::uint8_t, 65> releaseKey {
%s
};
} // namespace slitage::update""" % ",\n".join(lines))
EOF

echo "Skrev den publika nyckeln till Source/update/UpdateKey.h"
