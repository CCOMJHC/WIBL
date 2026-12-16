AWS_PROFILE='default'

CONTENT_ROOT=$(realpath "$(dirname $0)/../../../..")

if [ $# -gt 0 ] && [ "$1" == '--silent' ]; then
  SILENT=1
else
  SILENT=0
fi

if [ $SILENT -ne 1 ]; then
  echo "CONTENT_ROOT: ${CONTENT_ROOT}"
fi

WIBL_ROOT=$(git rev-parse --show-toplevel)
export WIBL_ROOT
if [ $SILENT -ne 1 ]; then
  echo "Using WIBL_ROOT: ${WIBL_ROOT}"
fi

WIBL_PYTHON_ROOT="${WIBL_ROOT}/wibl-python"
export WIBL_PYTHON_ROOT
if [ $SILENT -ne 1 ]; then
  echo "Using WIBL_PYTHON_ROOT: ${WIBL_PYTHON_ROOT}"
fi

UPLOAD_SERVER_ROOT="${WIBL_ROOT}/UploadServer"
export UPLOAD_SERVER_ROOT
if [ $SILENT -ne 1 ]; then
  echo "Using UPLOAD_SERVER_ROOT: ${UPLOAD_SERVER_ROOT}"
fi

AWS_BUILD='awsbuild'
export AWS_BUILD
if [ $SILENT -ne 1 ]; then
  echo "Using AWS_BUILD: ${AWS_BUILD}"
fi

WIBL_BUILD_LOCATION="${WIBL_PYTHON_ROOT}/${AWS_BUILD}"
export WIBL_BUILD_LOCATION
if [ $SILENT -ne 1 ]; then
  echo "Using WIBL_BUILD_LOCATION: ${WIBL_BUILD_LOCATION}"
fi

CERT_OUT_DIR="${WIBL_BUILD_LOCATION}/certs"
export CERT_OUT_DIR
if [ $SILENT -ne 1 ]; then
  echo "Using CERT_OUT_DIR: ${CERT_OUT_DIR}"
fi

AWS_TF_ROOT="${WIBL_PYTHON_ROOT}/scripts/cloud/AWS/Terraform"
export AWS_TF_ROOT
if [ $SILENT -ne 1 ]; then
  echo "Using AWS_TF_ROOT: ${AWS_TF_ROOT}"
fi

export AWS_PROFILE
if [ $SILENT -ne 1 ]; then
  echo "Using AWS_PROFILE: ${AWS_PROFILE}"
fi

TF_VARS="${AWS_TF_ROOT}/terraform.tfvars"
export TF_VARS
if [ $SILENT -ne 1 ]; then
  echo "Using TF_VARS: ${TF_VARS}"
fi

AWS_REGION=$(grep '^region =' ${TF_VARS} | cut -d '=' -f 2 | tr -d '" ')
export AWS_REGION
if [ $SILENT -ne 1 ]; then
  echo "Using AWS_REGION: ${AWS_REGION}"
fi

TF_STATE_BUCKET=$(grep '^terraform_state_bucket =' ${TF_VARS} | cut -d '=' -f 2 | tr -d '" ')
export TF_STATE_BUCKET
if [ $SILENT -ne 1 ]; then
  echo "Using TF_STATE_BUCKET: ${TF_STATE_BUCKET}"
fi

TF_STATE_KEY=$(grep '^terraform_state_key =' ${TF_VARS} | cut -d '=' -f 2 | tr -d '" ')
export TF_STATE_KEY
if [ $SILENT -ne 1 ]; then
  echo "Using TF_STATE_KEY: ${TF_STATE_KEY}"
fi

AWS_CLI="aws --profile ${AWS_PROFILE} --region ${AWS_REGION}"
export AWS_CLI
if [ $SILENT -ne 1 ]; then
  echo "Using AWS_CLI: ${AWS_CLI}"
fi

AWS_ACCOUNT_NUMBER=$(eval "${AWS_CLI} sts get-caller-identity --query Account --output text")
export AWS_ACCOUNT_NUMBER
if [ $SILENT -ne 1 ]; then
  echo "Using AWS_ACCOUNT_NUMBER: ${AWS_ACCOUNT_NUMBER}"
fi

# Read a subset UploadServer variables needed without polluting our environment with its...
UPLOAD_SERVER_VARS=$(
  source "${UPLOAD_SERVER_ROOT}/scripts/cloud/Terraform/aws/tf-aws-init.sh" --silent
  declare -p UPLOAD_SERVER_SCRIPTS_CERT_GEN UPLOAD_SERVER_AWS_TF_ROOT WIBL_UPLOAD_BINARY_PATH ADD_LOGGER_BINARY_PATH \
    WIBL_UPLOAD_CONFIG_PATH WIBL_UPLOAD_SERVER_PORT \
    WIBL_UPLOAD_CONFIG_PROTO WIBL_UPLOAD_CONFIG_PATH WIBL_UPLOAD_BINARY WIBL_UPLOAD_BINARY_PATH
)
eval "${UPLOAD_SERVER_VARS}"
export UPLOAD_SERVER_SCRIPTS_CERT_GEN UPLOAD_SERVER_AWS_TF_ROOT WIBL_UPLOAD_BINARY_PATH ADD_LOGGER_BINARY_PATH \
  WIBL_UPLOAD_CONFIG_PATH WIBL_UPLOAD_SERVER_PORT \
  WIBL_UPLOAD_CONFIG_PROTO WIBL_UPLOAD_CONFIG_PATH WIBL_UPLOAD_BINARY WIBL_UPLOAD_BINARY_PATH

WIBL_UPLOAD_BUCKET_NAME="$(grep '^incoming_bucket_name\s*=\s*' ${TF_VARS} | cut -d '=' -f 2 | tr -d '"' | tr -d ' ')-${AWS_ACCOUNT_NUMBER}-${AWS_REGION}-an"
export WIBL_UPLOAD_BUCKET_NAME
if [ $SILENT -ne 1 ]; then
  echo "Using WIBL_UPLOAD_BUCKET_NAME: ${WIBL_UPLOAD_BUCKET_NAME}"
fi

WIBL_UPLOAD_SNS_TOPIC_NAME=$(grep '^conversion_topic_name\s*=\s*' ${TF_VARS} | cut -d '=' -f 2 | tr -d '"' | tr -d ' ')
export WIBL_UPLOAD_SNS_TOPIC_NAME
if [ $SILENT -ne 1 ]; then
  echo "Using WIBL_UPLOAD_SNS_TOPIC_NAME: ${WIBL_UPLOAD_SNS_TOPIC_NAME}"
fi

WIBL_UPLOAD_SNS_TOPIC_ARN="arn:aws:sns:${AWS_REGION}:${AWS_ACCOUNT_NUMBER}:${WIBL_UPLOAD_SNS_TOPIC_NAME}"
export WIBL_UPLOAD_SNS_TOPIC_ARN
if [ $SILENT -ne 1 ]; then
  echo "Using WIBL_UPLOAD_SNS_TOPIC_ARN: ${WIBL_UPLOAD_SNS_TOPIC_ARN}"
fi
