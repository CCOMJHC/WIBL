#!/usr/bin/env bash
set -eu -o pipefail

CONTENT_ROOT=$(realpath "$(dirname $0)/../../../..")

source ${CONTENT_ROOT}/scripts/cloud/Terraform/aws/tf-aws-init.sh

echo "Generating WIBL upload-server AWS outputs..."
pushd ${AWS_TF_ROOT}
echo "Running terraform refresh..."
terraform refresh \
  -var "wibl_upload_tf_root=${UPLOAD_SERVER_AWS_TF_ROOT}" \
  -var "wibl_upload_binary_path=${WIBL_UPLOAD_BINARY_PATH}" \
  -var "add_logger_binary_path=${ADD_LOGGER_BINARY_PATH}" \
  -var "wibl_upload_config_path=${WIBL_UPLOAD_CONFIG_PATH}" \
  -var "wibl_certs_path=${CERTS_DEST}"

echo "Running terraform output..."
terraform output
popd
