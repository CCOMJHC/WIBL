#!/usr/bin/env bash
set -eu -o pipefail

CONTENT_ROOT=$(realpath "$(dirname $0)/../../../..")

source ${CONTENT_ROOT}/scripts/cloud/Terraform/aws/tf-aws-init.sh

echo "Generating WIBL upload-server AWS outputs..."
pushd ${AWS_TF_ROOT}
#echo "Running terraform init..."
#terraform init

echo "Running terraform output..."
terraform output
popd
