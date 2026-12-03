output "main_vpc_id" {
    value = aws_vpc.main_vpc.id
}

output "public_subnet1" {
    value = aws_subnet.public_subnet_1.id
}

output "public_subnet2" {
    value = aws_subnet.public_subnet_2.id
}

output "private_subnet" {
    value = aws_subnet.private_subnet_1.id
}

output "private_sg" {
    value = aws_security_group.private_sg.id
}

output "private_rds_sg_id" {
    value = aws_security_group.private_rds_sg.id
}

output "manager_db_subnet_group_name" {
    value = aws_db_subnet_group.manager_db_subnet_group.name
}

output "manager_url" {
    value = "http://${aws_lb.wibl_manager.dns_name}"
}

output "alb_url" {
    value = "https://${aws_lb.frontend_alb.dns_name}"
}

output "oai_iam_arn" {
    value = aws_cloudfront_origin_access_identity.static_oai.iam_arn
}

output "frontend_hostname" {
    value = aws_cloudfront_distribution.frontend.domain_name
}
