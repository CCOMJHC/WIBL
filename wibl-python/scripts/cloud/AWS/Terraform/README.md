# WIBL Terraform AWS Build Instructions

## Usage
First, install the WIBL cloud data processing tools using Terraform as described in the "Setup" section below.

Next, load the WIBL frontend in your web browser. You can find the hostname for the WIBL frontend associated
with your installation by running:
```shell
$ terraform output frontend_hostname
"xyz1abc2efg3hi.cloudfront.net"
```

To log into your instance of the WIBL frontend, use the `superuser_username` and `superuser_password` you 
specified in the file `terraform.tfvars` file, as instructed in the instructions below.

You can upload dummy test data to your upload server using the [test-upload-server.sh](test/test-upload-server.sh)
script. You need to pass in a logger ID and password:
```shell
$ ./test/test-upload-server.sh TNNAME-F94E871E-8A66-4614-9E10-628FFC49540A 3D570770-880B-4AA5-8701-14CEDD0B7F0F
```

The output from `test-upload-server.sh` should end in something like the following lines:
```shell
* upload completely sent off: 1709613 bytes
< HTTP/1.1 200 OK
< Content-Type: application/json
< Date: Wed, 02 Dec 2026 20:29:57 GMT
< Content-Length: 20
<
* Connection #0 to host 54.198.51.118 left intact
{"status":"success"}%
```

Finally, use your instance of WIBL frontend to examine the processing metadata for the test file.

Alternatively, you can also post dummy test data to the system using the [test_lambda.sh](test/test_lambda.sh) script. 
This will not use the upload server, but will upload data into your `incoming_bucket_name` S3 bucket and then use 
the `conversion_start_lambda_name` lambda to trigger processing for the file uploaded to S3. To use `test_lambda.sh`, 
you'll first need to create a Python virtual environment:
```shell
$ python3 -m venv venv-test && \
  source venv-test/bin/activate && \
  pip install -r test/requirements.txt
```

Then run the script:
```shell
$ ./test/test_lambda.sh
```

Finally, use your instance of WIBL frontend to examine the processing metadata for the test file.


## Setup
The following software items must be installed and configured before continuing

- Docker
- AWS CLI
- Terraform

### Set AWS permissions for your IAM user
Using the IAM section of the AWS console, you must create a permission policy to grant permissions to create,
modify, delete the AWS resources that constitute a working WIBL cloud data processing instance.

To do so, first, create an IAM group called "wibl-admin", when you create this group, you can associate it with
the IAM user you will use to create and manage WIBl AWS resources.

Next create an inline permission policy on the `wibl-admin` group called "wibl-tf-required-permissions", and use the
following JSON document as the contents of the policy:
```JSON
{
	"Version": "2012-10-17",
	"Statement": [
		{
			"Sid": "",
			"Effect": "Allow",
			"Action": [
				"ec2:AllocateAddress",
                "ec2:AssociateAddress",
				"ec2:AssociateRouteTable",
				"ec2:AttachInternetGateway",
				"ec2:AuthorizeSecurityGroupEgress",
				"ec2:AuthorizeSecurityGroupIngress",
				"ec2:CreateInternetGateway",
				"ec2:CreateNatGateway",
				"ec2:CreateRoute",
				"ec2:CreateRouteTable",
				"ec2:CreateSecurityGroup",
				"ec2:CreateSubnet",
				"ec2:CreateTags",
				"ec2:CreateVpc",
				"ec2:CreateVpcEndpoint",
				"ec2:DeleteInternetGateway",
                "ec2:DeleteKeyPair",
				"ec2:DeleteNatGateway",
                "ec2:DeleteNetworkInterface",
				"ec2:DeleteRouteTable",
				"ec2:DeleteSecurityGroup",
				"ec2:DeleteSubnet",
				"ec2:DeleteVpc",
				"ec2:DeleteVpcEndpoints",
				"ec2:DescribeAddresses",
				"ec2:DescribeAddressesAttribute",
				"ec2:DescribeInternetGateways",
				"ec2:DescribeNatGateways",
				"ec2:DescribeNetworkInterfaces",
				"ec2:DescribeVpcEndpoints",
				"ec2:DescribePrefixLists",
				"ec2:DescribeRouteTables",
				"ec2:DescribeSecurityGroupRules",
				"ec2:DescribeSecurityGroups",
				"ec2:DescribeSubnets",
				"ec2:DescribeVpcAttribute",
				"ec2:DescribeVpcs",
				"ec2:DetachInternetGateway",
				"ec2:DisassociateAddress",
				"ec2:DisassociateRouteTable",
                "ec2:ImportKeyPair",
				"ec2:ModifySecurityGroupRules",
				"ec2:ModifyVpcAttribute",
				"ec2:ReleaseAddress",
				"ec2:RevokeSecurityGroupEgress",
				"ec2:RevokeSecurityGroupIngress",
                "ec2:TerminateInstances",
				"elasticloadbalancing:AddTags",
				"elasticloadbalancing:CreateListener",
				"elasticloadbalancing:CreateLoadBalancer",
				"elasticloadbalancing:CreateRule",
				"elasticloadbalancing:CreateTargetGroup",
				"elasticloadbalancing:DeleteListener",
				"elasticloadbalancing:DeleteLoadBalancer",
				"elasticloadbalancing:DeleteRule",
				"elasticloadbalancing:DeleteTargetGroup",
				"elasticloadbalancing:DescribeListenerAttributes",
				"elasticloadbalancing:DescribeListeners",
				"elasticloadbalancing:DescribeLoadBalancerAttributes",
				"elasticloadbalancing:DescribeLoadBalancers",
				"elasticloadbalancing:DescribeRules",
				"elasticloadbalancing:DescribeTags",
				"elasticloadbalancing:DescribeTargetGroups",
				"elasticloadbalancing:DescribeTargetGroupAttributes",
				"elasticloadbalancing:ModifyLoadBalancerAttributes",
				"elasticloadbalancing:ModifyTargetGroupAttributes",
				"geo:CreateMap",
				"geo:DeleteMap",
				"geo:DescribeMap",
                "iam:AddRoleToInstanceProfile",
				"iam:AttachRolePolicy",
                "iam:CreateInstanceProfile",
				"iam:CreatePolicy",
				"iam:CreateRole",
                "iam:DeleteInstanceProfile",
				"iam:DeletePolicy",
				"iam:DeleteRole",
				"iam:DeleteRolePolicy",
				"iam:DetachRolePolicy",
                "iam:GetInstanceProfile",
				"iam:GetPolicy",
				"iam:GetPolicyVersion",
				"iam:GetRole",
				"iam:GetRolePolicy",
				"iam:ListAttachedRolePolicies",
				"iam:ListEntitiesForPolicy",
				"iam:ListInstanceProfilesForRole",
				"iam:ListPolicyVersions",
				"iam:ListRolePolicies",
				"iam:PassRole",
				"iam:PutRolePolicy",
                "iam:RemoveRoleFromInstanceProfile",
                "iam:UpdateAssumeRolePolicy",
				"logs:CreateLogGroup",
				"logs:DeleteLogGroup",
				"logs:DescribeLogGroups",
				"logs:ListTagsForResource",
				"logs:PutRetentionPolicy",
				"ssm:AddTagsToResource",
				"ssm:DeleteParameter",
				"ssm:DescribeParameters",
				"ssm:GetParameter",
				"ssm:ListTagsForResource",
				"ssm:PutParameter"
			],
			"Resource": "*"
		}
	]
}
```

You will also need to add the following AWS-managed policies to `wibl-admin` group:

 - AmazonEC2ContainerRegistryFullAccess
 - AmazonECS_FullAccess
 - AmazonElastiCacheFullAccess
 - AmazonRDSFullAccess
 - AmazonS3FullAccess
 - AmazonSNSFullAccess
 - AWSCloudTrail_FullAccess
 - AWSLambda_FullAccess
 - CloudFrontFullAccess
 - SecretsManagerReadWrite


### 1. Changing default configurations
Inside the [tf-configure-step-1.bash](./tf-configure-step-1.bash) file there are two variables that must be examined.
First is a variable called `PROVIDER_PREFIX`, which must be unique to each installation of the WIBL cloud processing
tools on AWS. Replace the value inside the quotation marks with a unique name to apply to all resources. Due to the 
nature of the cloud, all AWS components must have name unique to its region, type. So, the value given will be used 
to create unique names for all necessary resources.

Example: `PROVIDER_PREFIX='unhjhc'`

Whatever `PROVIDER_PREFIX` you choose, make sure it is less than 13 characters long (since the provider prefix will be
combined with various suffixes to generate S3 bucket names, which must be less than 64 characters) and otherwise 
complies with the AWS 
[general purpose bucket naming rules](https://docs.aws.amazon.com/AmazonS3/latest/userguide/bucketnamingrules.html#general-purpose-bucket-names). Also, since the prefix is used as part of RDS database names, it must
begin with a letter and contain only alphanumeric characters.

Next, verify that the variable `WIBL_AWS_REGION` is set to the AWS region you wish to deploy to. This must be a 
[valid AWS region code](https://docs.aws.amazon.com/global-infrastructure/latest/regions/aws-regions.html).

Once you have made the desired changes to `tf-configure-step-1.bash`, run it. This script will generate two files:
`main.tf` and `terraform.tfvars`, both inside the [Terraform](../Terraform) folder. You shouldn't need to make any
changes in `main.tf`. `terraform.tfvars` contains three sections, variables that must be changed, variables that 
are optional to change, and variables that do not need to be changed. 

#### Variables That Need To Be Changed:
- `DCDB_provider_id`: Replace with your given DCDB provider id.
- `superuser_username`/`superuser_password`: Choose the main username and password used to access the frontend dashboard.
- `frontend_secret_key`: Following the directions is the `terraform.tfvars` file to generate a Django secret. The script 
to do so is located [here](./generate_secret.sh).
- `origin_secret`: This password phrase adds an extra level of security between the CloudFront module and the 
frontend's load balancer. Run the generate_secret script again to create a new value.
- `DCDB_mode`: By default the test mode is active. To switch to using the production URL, set this variable to 1.
- `upload_server_ssh_cidr_block`: This controls the range of public IP addresses that can access the [UploadServer](../../../../../UploadServer/README.md) via SSH. You *must* change this from the default, which is `127.0.0.1/32' (and will not allow any SSH access, which will cause deployment of the UploadServer to fail). For example, if your public IP address is "128.2.3.4" you would set `upload_server_ssh_cidr_block` to "128.2.3.4/32". You can find the public IPv4 address that your computer is currently using by using a website such as [Whats My IP](https://whatsmyip.com). You can specify IP address ranges my modifying the number after "/" (a value of "32" indicates a single address). For more information, see [here](https://en.wikipedia.org/wiki/Classless_Inter-Domain_Routing).

#### Variables That Can Optionally Changed: 
- `frontend_db_size`/`manager_db_size`: This variable sets the size, in gigabytes, of the respective databases. The frontend database only contains bookkeeping information for user logins and common caching while the manager database contains 
all the file metadata that is currently in the system. If you come across storage space issues, 99% of the time it will be the 
manager database. 
- `frontend_db_user`/`manager_db_user`/`frontend_db_password`/`manager_db_password`: The database usernames and passwords are only used to internally access the database contents inside each separate AWS RDS instance. These values can be set for added security.

#### Other Mandatory Replacement Area:
- The `tf-configure-step-1.bash` script will also generate an empty text file name `default_auth.txt`. Inside of this file you must put your DCDB provider secret. If the secret is not copied into this file, the final steps of the data pipeline will fail.

### 2. Bootstrapping Terraform
Terraform is able to create, modify, and delete computing resources that were created using Terraform. To do this, 
Terraform must store state information about what resources have been created. This state information can be stored 
locally on a single computer. However, if the locally stored state information is lost, then you lose the ability to
automatically update or delete the AWS computing resources originally created by Terraform. To avoid this problem, 
Terraform state can be stored remotely in an S3 bucket. In addition to providing a disaster recovery solution, 
storing state in S3 allows multiple people/computers to manage a WIBL cloud processing system created with Terraform, 
and to do so asynchronously, without having to worry about one person's updates overwriting the other.

You can use the script [tf-configure-step-2.bash](tf-configure-step-2.bash) to create the S3 bucket to store Terraform state in. The 
name of the Terraform state bucket was automatically set in `main.tf` and `terraform.tfvars` by running 
`tf-configure-step-1.bash`. If for some reason you wish to change the Terraform state bucket name, key, or region,
make sure to make the same change in both `main.tf` and `terraform.tfvars`; the reason for the duplication is that
the Terraform S3 backend is initialized early when Terraform runs, before Terraform can read variables from 
`terraform.tfvars`. You must not change these values after you have run `tf-configure-step-2.bash`.

Before running `tf-configure-step-2.bash`, you must edit the `AWS_PROFILE` variable in [tf-aws-init.sh](tf-aws-init.sh)
to match the name of the [AWS CLI profile](https://docs.aws.amazon.com/cli/latest/userguide/cli-configure-files.html)
you wish to use.

Running `tf-configure-step-2.bash` will look something like this:

```
CONTENT_ROOT: /Users/USER_NAME/.../WIBL/wibl-python
Using AWS_TF_ROOT: /Users/USER_NAME/.../WIBL/wibl-python/scripts/cloud/AWS/Terraform
Using AWS_PROFILE: default
Using TF_VARS: /Users/USER_NAME/.../WIBL/wibl-python/scripts/cloud/AWS/Terraform/terraform.tfvars
Using AWS_REGION: us-east-2
Using TF_STATE_BUCKET: unhjhc-wibl-tf-state
Using TF_STATE_KEY: terraform/state/wibl-processing-server-deploy.tfstate
Using AWS_CLI: aws --profile default --region us-east-2
Using AWS_ACCOUNT_NUMBER: XXXXXXXXXXXX
Creating terraform state bucket unhjhc-wibl-tf-state in AWS region us-east-2...
{
    "Location": "https://unhjhc-wibl-tf-state.s3.amazonaws.com/"
}
Enabling bucket versioning in terraform state bucket unhjhc-wibl-tf-state...
Done.
```

### 3. Building The Lambda Package
This step only works if `docker` is currently running on your system. This step also require the "zip" command line 
tool. Inside the outer [Terraform](./) directory is a script called [build-lambda.sh](./build-lambda.sh), run this 
script.

To update the lambda code after it has been deployed, but without having to re-deploy the entire Terraform stack,
run the [update-lambda-code.sh](./update-lambda-code.sh) script.

### 4. Building The System With Terraform
This step also requires `docker` to work, so ensure it is running. First, run the `plan.sh` script inside the Terraform 
folder. This is where any you will be alerted of any misconfigured or missing variables. If script says "Plan: 125 to 
add, 0 to change, 0 to destroy." without returning any errors, run the next script `build.sh`. If you do experience any 
errors when running the `build.sh` script, you need to then run the `destroy.sh` script before you can attempt another 
build. 

> Note: If you experience the error, **Error: Backend configuration changed**, then run the [tf-reconfigure.sh](./tf-reconfigure.sh) script and try to build again.

> IMPORTANT: The system can take upwards of 15 to 25 minutes to fully build or destroy.

Once Terraform successfully creates all AWS resources, you will see a series of outputs from `build.sh`:
```shell
...
...
...
Apply complete! Resources: 161 added, 0 changed, 0 destroyed.

Outputs:

architecture = "arm64"
conversion_lambda_name = "unhjhctest-wibl-conversion-lambda"
conversion_start_lambda_name = "unhjhctest-wibl-conversion-start-lambda"
frontend_hostname = "1q2w3e4r5t6y7u.cloudfront.net"
incoming_bucket_name = "unhjhctest-wibl-incoming-bucket-XXXXXXXXXXXX-us-east-1-an"
python_version = "3.14"
submission_lambda_name = "unhjhctest-wibl-submission-lambda"
upload_server_ca_crt = "/Users/miles/ccom-repos/WIBL/UploadServer/awsbuild/certs/ca.crt"
upload_server_public_dns = "ec2-111-111-111-111.compute-1.amazonaws.com"
upload_server_public_ip = "111.111.111.111"
upload_server_ssh_connection_command = "ssh -o 'IdentitiesOnly yes' -i /Users/JANE_USER/repos/WIBL/wibl-python/scripts/cloud/AWS/Terraform/wibl-upload-server-key.pem ec2-user@ec2-111-111-111-111.compute-1.amazonaws.com"
validation_lambda_name = "unhjhctest-wibl-validation-lambda"
wibl_aws_region = "us-east-1"
```

See the "Configuring and testing UploadServer" section of the UploadServer 
[README](../../../../../UploadServer/README.md) to learn how to set up the upload server component of your WIBL cloud 
processing deployment and verify that everything is working as expected.

### Updating an exising system
To update an existing system without rebuilding and re-deploying the UploadServer (for example to update the 
`upload_server_ssh_cidr_block` variable in `terraform.tfvars`), simply run the `update.sh` script. This is the
preferred way of updating an existing system, unless you know that you need to update your UploadServer, which case
you can re-run `build.sh`.

> Note: You must backup your logger database, located at `/usr/local/wibl/upload-server/db/loggers.db`, before 
> re-running `build.sh`, otherwise, it will be replaced when the new upload server is deployed.

When running `update.sh`/`build.sh` to update your deployment, you may get an error such as the following:
```
╷
│ Error: Provider produced inconsistent result after apply
│
│ When applying changes to module.configure-lambda.aws_iam_policy_attachment.validation_lambda_s3_access_policy_attach, provider
│ "provider[\"registry.terraform.io/hashicorp/aws\"]" produced an unexpected new value: Root object was present, but now absent.
│
│ This is a bug in the provider, which should be reported in the provider's own issue tracker.
╵
╷
│ Error: Provider produced inconsistent result after apply
│
│ When applying changes to module.configure-lambda.aws_iam_policy_attachment.submission_lambda_s3_access_policy_attach, provider
│ "provider[\"registry.terraform.io/hashicorp/aws\"]" produced an unexpected new value: Root object was present, but now absent.
│
│ This is a bug in the provider, which should be reported in the provider's own issue tracker.
╵
```

If you get this error, try re-running `update.sh`/`build.sh` again.

> Note: If the changes you made were to `wibl-manager` or `wibl-frontend` ECS services, you will need to "Force new 
> deployment" under the "Update service" button in the ECS service console entry (either `wibl-manager-ecs-svc` or
> `wibl-frontend-ecs-svc`).

#### Updating UploadServer
To update an UploadServer binary in place, simply run the 
[update-upload-server.sh](update-upload-server.sh) script.

### How To Tear Down The System

> WARNING: This script destroys ALL resources, meaning all data put into 
> the system will be unrecoverable.

To destroy the resources in the cloud, including all AWS and docker resources, run the `destroy.sh` script. 
The following resources tend to take longer to destroy than their counter-parts. 
- module.configure-manager-ecs.aws_internet_gateway.ig_public
- module.configure-manager-ecs.aws_cloudfront_distribution.frontend

This is mostly due to a bug with AWS's resource state management system. AWS believes select lambda functions are still 
running, which can often leave multiple components hanging on each other waiting for the other to be destroyed. If it 
seems like this might be the case, using ^c to cancel the script and rerunning it may solve the issue.

