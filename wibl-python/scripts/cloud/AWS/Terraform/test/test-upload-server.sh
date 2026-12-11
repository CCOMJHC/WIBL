#!/usr/bin/env bash
set -eu -o pipefail

TEST_HOME=$(realpath "$(dirname $0)")
TF_HOME=$(realpath "$(dirname $0)/..")

WIBL_FILE=${TEST_HOME}/test_file.wibl
MD5_DIGEST=$(md5sum --quiet $WIBL_FILE)

LOGGER=$1
PASSWORD=$2

UPLOAD_SERVER_PUBLIC_IP=$(terraform -chdir=${TF_HOME} output -raw upload_server_public_ip)
UPLOAD_SERVER_CA_CRT=$(terraform -chdir=${TF_HOME} output -raw upload_server_ca_crt)

echo "Using UPLOAD_SERVER_PUBLIC_IP: ${UPLOAD_SERVER_PUBLIC_IP}..."

curl -v --http1.1 --tlsv1.2 --tls-max 1.2 \
	-u ${LOGGER}:${PASSWORD} \
	--cacert ${UPLOAD_SERVER_CA_CRT} --fail-with-body "https://${UPLOAD_SERVER_PUBLIC_IP}/update" \
	-H 'accept: application/json' \
    -H 'Content-Type: application/octet-stream' \
    -H "Digest: md5=${MD5_DIGEST}" \
    --data-binary "@${WIBL_FILE}"
