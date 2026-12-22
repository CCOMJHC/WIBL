/*! @file config.go
 * @brief Configuration services for the demonstration upload server
 *
 * Centralised configuration management for the demonstration upload server.  This reads
 * a JSON file for the configuration, and defaults to a standard configuration if no file
 * is available, or specified on server start.
 *
 * Copyright (c) 2024, University of New Hampshire, Center for Coastal and Ocean Mapping.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software
 * and associated documentation files (the "Software"), to deal in the Software without restriction,
 * including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the Software is furnished
 * to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or
 * substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS
 * OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 * WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
 * OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

package support

import (
	"encoding/json"
	"fmt"
	"io"
	"os"
)

// An APIParam provides parameters required to set up the server (e.g., the port to
// listen on).
type APIParam struct {
	Port            int   `json:"port"`
	IdleTimeoutMin  int64 `json:"idle_timeout_min"`
	ReadTimeoutSec  int64 `json:"read_timeout_sec"`
	WriteTimeoutSec int64 `json:"write_timeout_sec"`
	MaxUploadMB     int64 `json:"max_upload_mb"`
}

// A CloudParam provides parameters required to determine the back-end cloud structure
// for the system.
type CloudParam struct {
	Provider string `json:"provider"`
}

// An AWSParam provides all parameters required to talk with AWS.  Note that the credentials
// for interaction are typically done through environment variables, rather than from the JSON
// file
type AWSParam struct {
	Endpoint     string `json:"endpoint"`
	Region       string `json:"region"`
	UploadBucket string `json:"upload_bucket"`
	SNSTopic     string `json:"sns_topic"`
}

// A DBParam provides all parameters required to talk to the database holding logger credentials
// so that we can verify loggers when they attempt to connect.
type DBParam struct {
	Connection string `json:"connection"`
}

// A CertParam provides the paths at which the server cert and key can be loaded.
type CertParam struct {
	CertFile   string `json:"cert_file"`
	KeyFile    string `json:"key_file"`
	CACertFile string `json:"ca_cert"`
}

// A LoggingParam provides all parameters required to configure logging.
type LoggingParam struct {
	Level           string `json:"level"`
	ConsoleLog      string `json:"console_log"`      // Path of active console log file
	AccessLog       string `json:"access_log"`       // Path of active access log file
	MaxSizeMB       int    `json:"max_size_mb"`      // Maximum size of log files before they are rotated
	MaxAge          int    `json:"max_age"`          // Maximum age of log files before they are rotated
	MaxBackups      int    `json:"max_backups"`      // Maximum number of rotated logs to retain. Set to 0 to retain all.
	CompressRotated bool   `json:"compress_rotated"` // Whether to gzip compress rotated log files
}

// The Config object encapsulates all of the parameters required for the server, and
// subsequent upload of the data to the processing instances.
type Config struct {
	API     APIParam     `json:"api"`
	Cloud   CloudParam   `json:"cloud"`
	AWS     AWSParam     `json:"aws"`
	DB      DBParam      `json:"db"`
	Cert    CertParam    `json:"cert"`
	Logging LoggingParam `json:"logging"`
}

// NewConfig Generate a new Config object from a given JSON file.  Errors are returned
// if the file can't be opened, or if the JSON cannot be decoded to the Config type.
func NewConfig(filename string) (*Config, error) {
	config := new(Config)
	f, err := os.Open(filename)
	if err != nil {
		Errorf("failed to open %q for JSON configuration\n", filename)
		return nil, err
	}
	decoder := json.NewDecoder(f)
	if err := decoder.Decode(config); err != nil && err != io.EOF {
		Errorf("failed to decode JSON parameters from %q (%v)\n", filename, err)
		return nil, err
	}
	return config, nil
}

// NewDefaultConfig Generate a basic-functionality Config structure if there is no further information
// from the user (e.g., not JSON configuration file).  In this case it's unlikely that
// the upload to the S3 bucket is going to work, but at least the error messages will be
// illuminating.
func NewDefaultConfig() *Config {
	config := new(Config)
	config.API.Port = 8000
	config.API.IdleTimeoutMin = 1
	config.API.ReadTimeoutSec = 300
	config.API.WriteTimeoutSec = 300
	config.API.MaxUploadMB = 11
	config.Cloud.Provider = "debug"
	config.AWS.Region = "us-east-2"
	config.AWS.UploadBucket = "UNHJHC-wibl-incoming"
	config.AWS.SNSTopic = "UNHJHC-wibl-conversion"
	config.AWS.Endpoint = "http://localstack:4566"
	config.DB.Connection = "loggers.db"
	config.Cert.CertFile = "./certs/server.crt"
	config.Cert.KeyFile = "./certs/server.key"
	config.Logging.Level = "info"
	config.Logging.ConsoleLog = "./log/console.log"
	config.Logging.AccessLog = "./log/access.log"
	config.Logging.MaxSizeMB = 10
	config.Logging.MaxBackups = 5
	config.Logging.MaxAge = 1
	config.Logging.CompressRotated = true
	return config
}

// Canonicalise Validates and updates a Config instance to prepare one or more configuration values for more efficient
// runtime usage.
func (c *Config) Canonicalise() error {
	if c.API.MaxUploadMB < 1 {
		return fmt.Errorf("config value API.MaxUploadMB must be greater than 0")
	}
	c.API.MaxUploadMB = c.API.MaxUploadMB * 1024 * 1024

	return nil
}
