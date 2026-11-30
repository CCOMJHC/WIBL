#!/usr/bin/env bash
set -eu -o pipefail

CONTENT_ROOT=$(realpath "$(dirname $0)/../../../..")
source ${CONTENT_ROOT}/scripts/cloud/AWS/Terraform/tf-aws-init.sh

TF_LOG=DEBUG

# Build and Configure UploadServer
${CONTENT_ROOT}/scripts/cloud/AWS/Terraform/build-upload-server.sh

echo "UPLOAD_SERVER_AWS_TF_ROOT: ${UPLOAD_SERVER_AWS_TF_ROOT}"
echo "WIBL_PYTHON_ROOT: ${WIBL_PYTHON_ROOT}"
echo "WIBL_BUILD_LOCATION: ${WIBL_BUILD_LOCATION}"
echo "AWS_ACCOUNT_NUMBER: ${AWS_ACCOUNT_NUMBER}"
echo "WIBL_UPLOAD_BINARY_PATH: ${WIBL_UPLOAD_BINARY_PATH}"
echo "ADD_LOGGER_BINARY_PATH: ${ADD_LOGGER_BINARY_PATH}"
echo "WIBL_UPLOAD_CONFIG_PATH: ${WIBL_UPLOAD_CONFIG_PATH}"
echo "CERTS_DEST: ${CERTS_DEST}"
echo "AWS_TF_ROOT: ${AWS_TF_ROOT}"

terraform init -backend-config=backend.hcl && \
  terraform apply -auto-approve \
    -var="src_path=${WIBL_PYTHON_ROOT}" \
    -var="wibl_build_path=${WIBL_BUILD_LOCATION}" \
    -var="account_number=${AWS_ACCOUNT_NUMBER}" \
    -var "wibl_upload_tf_root=${UPLOAD_SERVER_AWS_TF_ROOT}" \
    -var "wibl_upload_binary_path=${WIBL_UPLOAD_BINARY_PATH}" \
    -var "add_logger_binary_path=${ADD_LOGGER_BINARY_PATH}" \
    -var "wibl_upload_config_path=${WIBL_UPLOAD_CONFIG_PATH}" \
    -var "wibl_certs_path=${CERTS_DEST}"
