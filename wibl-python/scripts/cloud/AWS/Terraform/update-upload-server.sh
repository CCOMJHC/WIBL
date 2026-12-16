#!/usr/bin/env bash
set -eu -o pipefail

CONTENT_ROOT=$(realpath "$(dirname $0)/../../../..")
source ${CONTENT_ROOT}/scripts/cloud/AWS/Terraform/tf-aws-init.sh --silent

echo "Building WIBL upload-server binary..."
${UPLOAD_SERVER_ROOT}/scripts/cloud/Terraform/aws/build-server.bash

EC2_DNS=$(terraform -chdir=${AWS_TF_ROOT} output -raw upload_server_public_dns)
EC2_KEY=$(terraform -chdir=${AWS_TF_ROOT} output -raw upload_server_identity_key)

# Copy rebuilt UploadServer binary to server
scp -o StrictHostKeyChecking=accept-new -i ${EC2_KEY} ${WIBL_UPLOAD_BINARY_PATH} ec2-user@${EC2_DNS}:/tmp/${WIBL_UPLOAD_BINARY}

# Stop UploadServer, replace with new binary, restart UploadServer
ssh -o StrictHostKeyChecking=accept-new -i ${EC2_KEY} ec2-user@${EC2_DNS} <<-EOF
sudo systemctl stop wibl-upload-server && \
  sudo mv /tmp/${WIBL_UPLOAD_BINARY} /usr/local/wibl/upload-server/bin
  sudo chown -R wibl:wibl /usr/local/wibl/upload-server/bin
  sudo -u wibl chmod 0500 /usr/local/wibl/upload-server/bin/*
  sudo setcap 'CAP_NET_BIND_SERVICE=+ep' /usr/local/wibl/upload-server/bin/${WIBL_UPLOAD_BINARY}
  sudo systemctl start wibl-upload-server
EOF
