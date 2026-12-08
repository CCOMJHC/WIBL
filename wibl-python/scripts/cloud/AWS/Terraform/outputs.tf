output "architecture" {
  value = var.architecture
}

output "python_version" {
  value = var.python_version
}

output "conversion_lambda_name" {
  value = var.conversion_lambda_name
}

output "conversion_start_lambda_name" {
  value = var.conversion_start_lambda_name
}

output "validation_lambda_name" {
  value = var.validation_lambda_name
}

output "submission_lambda_name" {
  value = var.submission_lambda_name
}

output "frontend_hostname" {
  value = module.configure-manager-ecs.frontend_hostname
}

output "wibl_aws_region" {
  value = var.region
}

output "incoming_bucket_name" {
  value = module.configure-buckets.incoming_bucket_full_name
}

# UploadServer outputs
output "upload_server_ssh_connection_command" {
  description = "Command to SSH into UploadServer EC2 instance"
  value       = "ssh -o 'IdentitiesOnly yes' -i ${module.upload-server.ec2_ssh_private_key_path} ec2-user@${module.public-ip.public_dns}"
}

output "upload_server_identity_key" {
  description = "Path to UploadServer EC2 identity key"
  value       = module.upload-server.ec2_ssh_private_key_path
}

output "upload_server_public_ip" {
  description = "Public IP address of the EC2 instance"
  value       = module.public-ip.public_ip
}

output "upload_server_public_dns" {
  description = "Public IP DNS name of the EC2 instance"
  value       = module.public-ip.public_dns
}

output "upload_server_ca_crt" {
  description = "Name of CA cert needed for HTTPS/TLS communication"
  value       = "${module.wibl-tls.certificate_directory}/ca.crt"
}
