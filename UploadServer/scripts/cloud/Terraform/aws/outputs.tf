output "upload_bucket_arn" {
  value = aws_s3_bucket.upload_bucket.arn
}

output "upload_topic_arn" {
  value = aws_sns_topic.upload_topic.arn
}

output "vpc_id" {
  description = "ID of the VPC"
  value       = aws_vpc.main.id
}

output "vpc_cidr" {
  description = "CIDR block of the VPC"
  value       = aws_vpc.main.cidr_block
}

output "subnet_id" {
  description = "ID of the public subnet"
  value       = aws_subnet.public.id
}

output "subnet_cidr" {
  description = "CIDR block of the public subnet"
  value       = aws_subnet.public.cidr_block
}

output "internet_gateway_id" {
  description = "ID of the Internet Gateway"
  value       = aws_internet_gateway.main.id
}

output "instance_id" {
  description = "ID of the EC2 instance"
  value       = module.upload_server.ec2_instance_id
}

output "instance_public_ip" {
  description = "Public IP address of the EC2 instance"
  value       = module.upload_server.ec2_instance_public_ip
}

output "instance_public_ip_dns" {
  description = "Public IP DNS name of the EC2 instance"
  value       = module.upload_server.ec2_instance_public_dns
}

output "instance_private_ip" {
  description = "Private IP address of the EC2 instance"
  value       = module.upload_server.ec2_instance_private_ip
}

output "tls_ca_crt" {
  description = "Name of CA cert needed for HTTPS/TLS communication"
  value       = "${module.wibl_tls.certificate_directory}/ca.crt"
}

output "ssh_key_name" {
  description = "Name of the SSH key pair"
  value       = module.upload_server.ec2_ssh_key_name
}

output "ssh_private_key_path" {
  description = "Path to the private SSH key file"
  value       = module.upload_server.ec2_ssh_private_key_path
}

output "ssh_connection_command" {
  description = "Command to SSH into the instance"
  value       = "ssh -o 'IdentitiesOnly yes' -i ${module.upload_server.ec2_ssh_private_key_path} ec2-user@${module.upload_server.ec2_instance_public_ip}"
}

output "security_group_id" {
  description = "ID of the security group"
  value       = module.upload_server.security_group_id
}
