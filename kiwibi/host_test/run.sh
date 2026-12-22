#!/bin/sh
# Essaie sur PC ce qui ne demande pas de carte.
#   $1 : le dossier de cJSON.c (dans « managed_components » d'un projet déjà compilé)
#   $2 : le dossier d'ESP-IDF, pour la même bibliothèque de chiffrement que les cartes
set -e
json=$(realpath "${1:?indiquer le dossier de cJSON.c}")
crypto=$(realpath "${2:?indiquer le dossier ESP-IDF}")/components/mbedtls/mbedtls/tf-psa-crypto
cd "$(dirname "$0")"
# La version envoyée à Kiwibi doit être celle du composant publié.
published=$(sed -n 's/^version: "\(.*\)"/\1/p' ../idf_component.yml | tr -d '\r')
grep -q "kSdkVersion = \"$published\"" ../include/kiwibi/Protocol.h || { echo "kSdkVersion differe de idf_component.yml ($published)"; exit 1; }
out=$(mktemp -d)
gcc -c "$json/cJSON.c" -o "$out/cJSON.o"
g++ -std=c++20 -Wall -Wextra -Werror -I ../include -I "$json" ProtocolTest.cpp ../src/Protocol.cpp "$out/cJSON.o" -o "$out/protocol"
"$out/protocol"

# Compilée une seule fois : elle ne change qu'avec ESP-IDF.
library=${TMPDIR:-/tmp}/kiwibi-psa
includes="-I $crypto/include -I $crypto/drivers/builtin/include"
if [ ! -f "$library/libcrypto.a" ]; then
  # ESP-IDF y ajoute deux en-têtes pour ses circuits de calcul, inutiles sur PC.
  mkdir -p "$library/empty/mbedtls" && cd "$library"
  touch empty/mbedtls/bignum.h empty/mbedtls/ecp.h
  # shellcheck disable=SC2086
  ls "$crypto"/core/*.c "$crypto"/platform/*.c "$crypto"/utilities/*.c "$crypto"/extras/*.c "$crypto"/drivers/builtin/src/*.c 2>/dev/null |
    xargs -P 8 -n 8 gcc -O1 -w -c $includes -I "$crypto/core" -I "$crypto/drivers/builtin/src" -I "$crypto/dispatch" \
      -I "$crypto/platform" -I "$crypto/utilities" -I "$crypto/extras" -I "$crypto/drivers/everest/include" -I "$crypto/drivers/p256-m" \
      -I "$crypto/drivers/pqcp/include" -I "$library/empty"
  ar rcs libcrypto.a ./*.o
  cd - > /dev/null
fi
# shellcheck disable=SC2086
g++ -std=c++20 -Wall -Wextra -Werror -ffunction-sections -Wl,--gc-sections -I ../include $includes \
  CipherTest.cpp ../src/Cipher.cpp "$library/libcrypto.a" -o "$out/cipher"
"$out/cipher"
