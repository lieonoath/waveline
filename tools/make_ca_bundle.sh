#!/bin/sh
# Builds romfs/certs/cacert.pem: a curated set of Mozilla-trusted roots that
# cover Spotify (api/accounts/i.scdn.co), LRCLIB and common CDNs. A small store
# keeps mbedTLS's per-connection parsing fast on the 3DS.
# Source: the Mozilla CA set shipped by Debian/Ubuntu's ca-certificates.
set -e
SRC=${MOZILLA_CERTS:-/usr/share/ca-certificates/mozilla}
OUT="$(dirname "$0")/../romfs/certs/cacert.pem"
mkdir -p "$(dirname "$OUT")"
: > "$OUT"
for n in ISRG_Root_X1 ISRG_Root_X2 DigiCert_Global_Root_G2 DigiCert_Global_Root_G3 \
         DigiCert_TLS_ECC_P384_Root_G5 DigiCert_TLS_RSA4096_Root_G5 \
         GTS_Root_R1 GTS_Root_R3 GTS_Root_R4 GlobalSign_Root_CA_-_R3 GlobalSign_Root_CA_-_R6 \
         GlobalSign_Root_E46 GlobalSign_Root_R46 Amazon_Root_CA_1 Amazon_Root_CA_2 Amazon_Root_CA_3 \
         Amazon_Root_CA_4 USERTrust_RSA_Certification_Authority USERTrust_ECC_Certification_Authority \
         COMODO_RSA_Certification_Authority COMODO_ECC_Certification_Authority \
         Sectigo_Public_Server_Authentication_Root_R46 Sectigo_Public_Server_Authentication_Root_E46 \
         Go_Daddy_Root_Certificate_Authority_-_G2 Starfield_Root_Certificate_Authority_-_G2 \
         Microsoft_RSA_Root_Certificate_Authority_2017 Microsoft_ECC_Root_Certificate_Authority_2017 \
         Certum_Trusted_Network_CA Certum_Trusted_Root_CA Certainly_Root_R1 Certainly_Root_E1 \
         DigiCert_Assured_ID_Root_G2 DigiCert_Assured_ID_Root_G3 DigiCert_Trusted_Root_G4 \
         IdenTrust_Commercial_Root_CA_1 SSL.com_TLS_RSA_Root_CA_2022 SSL.com_TLS_ECC_Root_CA_2022 \
         SSL.com_Root_Certification_Authority_RSA HARICA_TLS_RSA_Root_CA_2021 HARICA_TLS_ECC_Root_CA_2021; do
  f="$SRC/$n.crt"
  [ -f "$f" ] || { echo "missing $f" >&2; continue; }
  printf '# %s\n' "$n" >> "$OUT"
  cat "$f" >> "$OUT"
  echo >> "$OUT"
done
echo "wrote $(grep -c 'BEGIN CERT' "$OUT") roots to $OUT"
