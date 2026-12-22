output "ec2_instance_id" {
  description = "ID of the EC2 instance"
  value       = aws_instance.ec2_instance.id
}

output "ec2_instance_public_ip" {
  description = "Public IP DNS name of the EC2 instance"
  value       = aws_eip.wibl_upload_ip.public_ip
}

output "ec2_instance_public_dns" {
  description = "Public IP DNS name of the EC2 instance"
  value       = aws_eip.wibl_upload_ip.public_dns
}

output "ec2_instance_private_ip" {
  description = "Private IP address of the EC2 instance"
  value       = aws_instance.ec2_instance.private_ip
}

output "ec2_ssh_key_name" {
  description = "Name of the SSH key pair"
  value       = aws_key_pair.ec2_key_pair.key_name
}

output "ec2_ssh_private_key_path" {
  description = "Path to the private SSH key file"
  value       = local_file.private_key.filename
}

output "security_group_id" {
  description = "ID of the security group"
  value       = aws_security_group.wibl_upload_server.id
}
