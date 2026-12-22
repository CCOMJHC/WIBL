#!/usr/bin/env bash
set -eu -o pipefail

CONTENT_ROOT=$(realpath "$(dirname $0)/../../../..")
source ${CONTENT_ROOT}/scripts/cloud/AWS/Terraform/tf-aws-init.sh --silent

echo "Building WIBL upload-server binary..."
${UPLOAD_SERVER_ROOT}/scripts/cloud/Terraform/aws/build-server.bash

echo "Create WIBL upload-server certificate path..."
rm -rf ${CERT_OUT_DIR} && mkdir ${CERT_OUT_DIR}

echo "Creating WIBL upload-server AWS configuration..."
envsubst < "${WIBL_UPLOAD_CONFIG_PROTO}" > "${WIBL_UPLOAD_CONFIG_PATH}"
