variable "region" {
    description = "aws region"
    type = string
}

variable "src_path" {
    type = string
    description = "Path to the wibl-python directory"
}

variable "incoming_bucket_name" {
    description = "Name of the incoming s3 bucket"
    type = string
}

variable "staging_bucket_name" {
    description = "Name of the staging s3 bucket"
    type = string
}

variable "viz_bucket_name" {
    description = "Name of the viz s3 bucket"
    type = string
}

variable "static_bucket_name" {
    description = "Name of the bucket that holds the frontend's static files"
    type = string
}

variable "conversion_lambda_name" {
    description = "Name of the conversion lambda"
    type = string
}

variable "conversion_start_lambda_name" {
    description = "Name of the conversion start lambda"
    type = string
}

variable "validation_lambda_name" {
    description = "Name of the validation lambda"
    type = string
}

variable "submission_lambda_name" {
    description = "Name of the submission lambda"
    type = string
}

variable "viz_lambda_name" {
    description = "Name of the visualization lambda"
    type = string
}

variable "conversion_lambda_role_name" {
    description = "Name of the AWS IAM role attached to the conversion lambda"
    type = string
}

variable "conversion_start_lambda_role_name" {
    description = "Name of the AWS IAM role attached to the conversion start lambda"
    type = string
}

variable "validation_lambda_role_name" {
    description = "Name of the AWS IAM role attached to the validation lambda"
    type = string
}

variable "submission_lambda_role_name" {
    description = "Name of the AWS IAM role attached to the submission lambda"
    type = string
}

variable "viz_lambda_role_name" {
    description = "Name of the AWS IAM role attached to the visualization lambda"
    type = string
}

variable DCDB_provider_id {
    description = "The pre-provided ID used to upload the DCDB"
    type = string
}

variable DCDB_test_url {
    description = "The URL used to upload to the test DCDB server"
    type = string
}

variable DCDB_prod_url {
    description = "The URL used to upload to the production DCDB server"
    type = string
    sensitive = true
}

variable DCDB_mode {
    description = "If the value is 1, the production url will be used for DCDB upload, if it is 0 the test URL will be used."
    type = string
}

variable "conversion_topic_name" {
    description = "The name of the AWS SNS topic used to trigger the conversion lambda"
    type = string
}

variable "validation_topic_name" {
    description = "The name of the AWS SNS topic used to trigger the validation lambda"
    type = string
}

variable "submission_topic_name" {
    description = "The name of the AWS SNS topic used to trigger the submission lambda"
    type = string
}

variable "submitted_topic_name" {
    description = "The name of the AWS SNS used to notify of file submission"
    type = string
}

variable "wibl_build_path" {
    description = "The build path containing the compiled wibl executable"
    type = string
}

variable "architecture" {
    description = "The architecture ECS tasks and lambdas will run on"
    type = string
    default = "arm64"
}

variable "python_version" {
    description = "The Python version used by lambdas"
    type = string
    default = "3.14"
}

variable "lambda_aws_pandas_layer_version" {
    type = number
    default = 12
}

variable "account_number" {
    description = "User's default AWS account number"
    type = string
    sensitive = true
}

variable "manager_db_name" {
    description = "Manager's database name"
    type = string
}

variable "manager_db_size" {
    description = "The size of the managers database in GB"
    type = string
}

variable "manager_db_user" {
    description = "The Postgres username for the manager database"
    type = string
}

variable "manager_db_password" {
    description = "The Postgres password for the manager database"
    type = string
    sensitive = true
}

variable "frontend_db_name" {
    description = "Frontend's database name"
    type = string
}

variable "frontend_db_size" {
    description = "The size of the frontend database in GB"
    type = string
}

variable "frontend_db_user" {
    description = "The Postgres username for the frontend database"
    type = string
}

variable "frontend_db_password" {
    description = "The Postgres password for the frontend database"
    type = string
    sensitive = true
}

variable "superuser_username" {
    description = "The Django superuser's username for the frontend"
    type = string
}

variable "superuser_password" {
    description = "The Django superuser's password for the frontend"
    type = string
    sensitive = true
}

variable "frontend_secret_key" {
    description = "The Django secret key used to encrypt the frontend"
    type = string
    sensitive = true
}

variable "debug_mode" {
    type = string
}

variable "origin_secret" {
    description = "A unique value used to encrypt traffic between the CloudFront and the frontend's load balancer"
    type = string
    sensitive = true
}

variable "map_name" {
    type = string
}

variable "auth_file_name" {
    description = "The name of the file located in the 'auth' folder that contains your DCDB provider auth string"
    type = string
    default = "default_auth.txt"
}

# UploadServer variables
variable "wibl_upload_tf_root" {
    description = "Path to upload server TF directory"
    type        = string
    default     = "../UploadServer/scripts/cloud/Terraform/aws"
}

variable "wibl_upload_binary_path" {
  description = "Path to upload server compiled binary to be provisioned to the EC2 image"
  type        = string
  default     = "aws-build/upload-server"
}

variable "add_logger_binary_path" {
  description = "Path to add-logger compiled binary to be provisioned to the EC2 image"
  type        = string
  default     = "aws-build/add-logger"
}

variable "wibl_upload_config_path" {
  description = "Path to upload server config file to be provisioned to the EC2 image"
  type        = string
  default     = "aws-build/config.json"
}

variable "wibl_certs_path" {
  description = "Path to upload server TLS certificate files to be provisioned to the EC2 image"
  type        = string
  default     = "aws-build/certs"
}

variable "upload_server_scripts_cert_gen" {
  description = "Path to script used to generate self-signed TLS cert for upload server"
  type        = string
}

variable "upload_server_instance_type" {
  description = "EC2 instance type"
  type        = string
  default     = "t4g.micro"
}

variable "upload_server_ami_ids" {
  description = "AMI ID for the EC2 instance"
  type        = map(string)
}

variable "upload_server_ssh_cidr_block" {
  description = "CIDR block allowed to SSH into the instance"
  type        = string
}

# Terraform backend variables
variable "terraform_state_bucket" {
    description = "The name given to the s3 bucket that holds the terraform state document"
    type = string
}

variable "terraform_state_key" {
    description = "The path to the state file inside of the s3 bucket"
    type = string
}
