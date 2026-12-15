#!/bin/bash
# This generates a set of certificates for self-signing, which can be used for testing the logger on the
# local network.  These should not, obviously, be used in production over the open internet!  The IP address
# of the test server connected to the logger's WiFi is almost always 192.168.4.2 (the logger is always
# 192.168.4.1 when booted as an AP), which is assumed in the CA and server setup below.  You may have to adjust
# for your particular test environment.  You should obviously also change the SUBJECT_* variable descriptions.
#
# Typically, you'd want to make the certificates in ./certs (the Go code also assumes that it'll find them
# there).  Note that you need to upload ca.cert to the logger to allow for TLS to work, but the upload
# mechanism assumes something that will be *.txt; you can simply copy ca.cert to ca-cert.txt for this.
#
# The source for this came from a GitHub issue report (https://github.com/espressif/arduino-esp32/issues/6060),
# so attribution is unknown (apart from the username, which leads to https://github.com/potatcode).  We'd like
# to thank the contributor for providing the clues on how to generate the certificates required for this
# correctly.
#
# As a consequence of the unknown status of this script, this file has no license information.  We'd assume that
# it's effectively public domain, or at least open source, but have no evidence to that effect.

CLIENT_HOSTNAME="wibl-logger"
VALID_TIME_START="19700101000000Z"
VALID_TIME_END="20370101000000Z"

if [ -z "${CERT_OUT_DIR-}" ]; then
  CERT_OUT_DIR="certs"
fi
echo "Using CERT_OUT_DIR: ${CERT_OUT_DIR}..."

if [ -z "${SERVER_IP-}" ]; then
  SERVER_IP="127.0.0.1"
fi
echo "Using SERVER_IP: ${SERVER_IP}..."

if [ -z "${SERVER_DNS-}" ]; then
  SERVER_DNS="localhost"
fi
echo "Using SERVER_DNS: ${SERVER_DNS}..."

SUBJECT_CA="/C=US/ST=NewHampshire/L=Durham/O=CCOM-JHC/OU=CA/CN=WIBL UploadServer CA"
SUBJECT_SERVER="/C=US/ST=NewHampshire/L=Durham/O=CCOM-JHC/OU=Server/CN=${SERVER_DNS}"
SUBJECT_CLIENT="/C=US/ST=NewHampshire/L=Durham/O=CCOM-JHC/OU=Client/CN=${CLIENT_HOSTNAME}"

SAN="subjectAltName=DNS:${SERVER_DNS},IP:${SERVER_IP}"

mkdir -p ${CERT_OUT_DIR}

function generate_CA () {
   echo "$SUBJECT_CA"
   openssl req -x509 -nodes -sha256 -newkey rsa:2048 -subj "$SUBJECT_CA" \
      -not_before "$VALID_TIME_START" -not_after "$VALID_TIME_END" \
      -addext "basicConstraints = critical, CA:TRUE" \
      -addext "keyUsage = critical, keyCertSign, cRLSign" \
      -addext "subjectKeyIdentifier = hash" \
      -keyout "${CERT_OUT_DIR}/ca.key" -out "${CERT_OUT_DIR}/ca.crt"
}

function generate_server () {
   echo "$SUBJECT_SERVER"
   openssl req -nodes -sha256 -new -subj "$SUBJECT_SERVER" \
      -addext $SAN \
      -addext "basicConstraints = critical, CA:FALSE" \
      -addext "keyUsage = critical, digitalSignature, keyEncipherment" \
      -addext "extendedKeyUsage = serverAuth" \
      -keyout "${CERT_OUT_DIR}/server.key" -out "${CERT_OUT_DIR}/server.csr"
   openssl x509 -req -copy_extensions copy -sha256 \
      -in "${CERT_OUT_DIR}/server.csr" -CA "${CERT_OUT_DIR}/ca.crt" -CAkey "${CERT_OUT_DIR}/ca.key" \
      -CAcreateserial -out "${CERT_OUT_DIR}/server.crt" \
      -not_before "$VALID_TIME_START" -not_after "$VALID_TIME_END"
}

function generate_client () {
   echo "$SUBJECT_CLIENT"
   openssl req -new -nodes -sha256 -subj "$SUBJECT_CLIENT" \
      -addext $SAN \
      -out "${CERT_OUT_DIR}/client.csr" -keyout "${CERT_OUT_DIR}/client.key"
   openssl x509 -req -sha256 -in "${CERT_OUT_DIR}/client.csr" -CA "${CERT_OUT_DIR}/ca.crt" -CAkey "${CERT_OUT_DIR}/ca.key" \
      -CAcreateserial -out "${CERT_OUT_DIR}/client.crt" \
      -not_before "$VALID_TIME_START" -not_after "$VALID_TIME_END"
}

generate_CA
generate_server
generate_client