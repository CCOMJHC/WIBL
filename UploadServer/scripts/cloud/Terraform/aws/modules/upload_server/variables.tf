variable "aws_region" {
  description = "AWS region"
  type        = string
  default     = "us-east-2"
}

variable "vpc_id" {
  description = "VPC to assign EC2 instance(s) to"
  type        = string
}

variable "public_subnet_id" {
  description = "Public subnet to assign EC2 instance(s) to"
  type        = string
}

variable "public_ip_id" {
  description = "Public IP address to associate with EC2 instance"
  type        = string
}

variable "upload_bucket_arn" {
  description = "Bucket to store uploaded files to"
  type        = string
}

variable "upload_sns_topic_arn" {
  description = "SNS topic to notify on upload"
  type        = string
}

variable "wibl_upload_ec2_instance_role_name" {
  description = "Name of upload server EC2 instance role"
  type        = string
  default     = "wibl_upload_ec2_instance_role"
}

variable "wibl_upload_iam_instance_profile_name" {
  description = "Name of IAM instance profile for upload server"
  type        = string
  default     = "wibl_upload_profile"
}

variable "wibl_tls_certificate_directory" {
  description = "Directory where TLS certs are stored"
  type        = string
}

variable "ec2_private_key_dir" {
  description = "Directory in which to store private key used for provisioning files to EC2 instance(s)"
  type        = string
}

variable "user_data_script_path" {
  description = "Path to user data script used to install necessary software packages and setup server directories"
  type        = string
}

variable "wibl_upload_binary_path" {
  description = "Path to upload server compiled binary to be provisioned to the EC2 image"
  type        = string
  default     = "awsbuild/upload-server"
}

variable "add_logger_binary_path" {
  description = "Path to add-logger compiled binary to be provisioned to the EC2 image"
  type        = string
  default     = "awsbuild/add-logger"
}

variable "wibl_upload_config_path" {
  description = "Path to upload server config file to be provisioned to the EC2 image"
  type        = string
  default     = "awsbuild/config.json"
}

variable "wibl_certs_path" {
  description = "Path to upload server TLS certificate files to be provisioned to the EC2 image"
  type        = string
  default     = "awsbuild/certs"
}

variable "upload_bucket_name" {
  description = "Name of the S3 bucket to write uploads to"
  type = string
}

variable "upload_sns_topic_name" {
  description = "Name of the SNS topic to notify on upload"
  type = string
}

variable "availability_zone" {
  description = "Availability zone for the subnet"
  type        = string
  default     = "us-east-2a"
}

variable "vpc_cidr" {
  description = "CIDR block for VPC"
  type        = string
  default     = "10.0.0.0/16"
}

variable "subnet_cidr" {
  description = "CIDR block for public subnet"
  type        = string
  default     = "10.0.1.0/24"
}

variable "key_name" {
  description = "Name for the SSH key pair"
  type        = string
  default     = "wibl-upload-server-key"
}

variable "instance_name" {
  description = "Name tag for the EC2 instance and related resources"
  type        = string
  default     = "wibl-upload-server"
}

variable "instance_type" {
  description = "EC2 instance type"
  type        = string
  default     = "t4g.micro"
}

variable "ami_id" {
  description = "AMI ID for the EC2 instance"
  type        = string
}

variable "wibl_upload_server_port" {
  description = "TCP port that upload-server should listen on"
  type        = number
  default     = 443
}

variable "ssh_cidr_block" {
  description = "CIDR block allowed to SSH into the instance"
  type        = string
  default     = "0.0.0.0/0"  # Warning: Allows SSH from anywhere. Restrict in production!
}

variable "https_cidr_block" {
  description = "CIDR block allowed to HTTPS into the instance"
  type        = string
  default     = "0.0.0.0/0"  # Note: Allows HTTPS from anywhere.
}

variable "root_volume_size" {
  description = "Size of root volume in GB"
  type        = number
  default     = 20
}
