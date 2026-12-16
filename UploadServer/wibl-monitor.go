/*! @file wibl-monitor.go
 * @brief Demonstration upload server for WIBL loggers with auto-upload enabled.
 *
 * Although it is generally the case that WIBL loggers run without internet connection (most
 * small boats of opportunity don't have always-on connectivity), there are some use cases where
 * connectivity may be available, and the logger can upload files automatically to a server
 * (at which point it can be proxied into the S3 bucket for processing).  This code provides
 * the minimal core functionality for the server side of the protocol (the client side is in the
 * logger firmware) as a demonstration of what's required for an industrial-grade server
 * implementation.
 *
 * The code for TLS support and BasicAuth is heavily based on the information provided by Alex
 * Edwards here https://www.alexedwards.net/blog/basic-authentication-in-go.  That code has an MIT
 * license, which is the same as that used for the rest of the project, so it's included below.
 *
 * Copyright (c) 2024, University of New Hampshire, Center for Coastal and Ocean Mapping, and
 * Alex Edwards (BasicAuth and TLS implementation)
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

/*
Wibl-monitor demonstrates the server end of the WIBL logger upload protocol.
The code generates an HTTP server with two end-points:
  - checkin, which is used by loggers to report status information (and check the server is accessible)
  - update, which is used by loggers to transfer files for processing

Usage:

	wibl-monitor [flags]

The flags are:

	-config
		Specify a JSON format file to configure the server

Without flags, the code generates a default configuration for the server, typically
bringing it up on a non-constrained port (see support/config.go for details).
*/
package main

import (
	"crypto/md5"
	"crypto/tls"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"net/http"
	"os"
	"strconv"
	"strings"
	"time"

	"ccom.unh.edu/wibl-monitor/src/api"
	"ccom.unh.edu/wibl-monitor/src/cloud"
	"ccom.unh.edu/wibl-monitor/src/support"

	"github.com/google/uuid"
)

var server_config *support.Config
var debug_logging bool = false

func main() {
	fs := flag.NewFlagSet("monitor", flag.ExitOnError)
	configFile := fs.String("config", "", "Filename to load JSON configuration")

	var err error

	if err = fs.Parse(os.Args[1:]); err != nil {
		support.Errorf("failed to parse command line parameters (%v)\n", err)
		os.Exit(1)
	}

	if len(*configFile) > 0 {
		var err error
		server_config, err = support.NewConfig(*configFile)
		if err != nil {
			support.Errorf("failed to generate configuration from %q (%v)\n", *configFile, err)
			os.Exit(1)
		}
	} else {
		server_config = support.NewDefaultConfig()
	}
	if err = server_config.Canonicalise(); err != nil {
		support.Errorf("invalid configuration from %q, error was: (%v)\n", *configFile, err)
		os.Exit(1)
	}
	debug_logging = server_config.Logging.Level == "debug"

	// Configure logging, including console and access logs
	support.ConfigureLogging(server_config)

	address := fmt.Sprintf(":%d", server_config.API.Port)
	var db support.DBConnection
	if db, err = support.NewDatabase(server_config.DB.Connection); err != nil {
		support.Errorf("failed to open database connection for logger information")
		os.Exit(1)
	}
	if err = db.Setup(); err != nil {
		support.Errorf("database error")
		os.Exit(1)
	}

	mux := http.NewServeMux()
	mux.HandleFunc("/", syntax)
	mux.HandleFunc("/robots.txt", robots)
	mux.HandleFunc("/checkin", support.BasicAuth(status_updates, db))
	mux.HandleFunc("/update", support.BasicAuth(file_transfer, db))

	srv := &http.Server{
		Addr:         address,
		Handler:      mux,
		ErrorLog:     log.New(support.LogWriter{Logfn: support.Errorf}, "", 0),
		IdleTimeout:  time.Duration(server_config.API.IdleTimeoutMin) * time.Minute,
		ReadTimeout:  time.Duration(server_config.API.ReadTimeoutSec) * time.Second,
		WriteTimeout: time.Duration(server_config.API.WriteTimeoutSec) * time.Second,
		TLSConfig: &tls.Config{
			MinVersion: tls.VersionTLS12,
			MaxVersion: tls.VersionTLS12,
			CurvePreferences: []tls.CurveID{
				tls.CurveP256,
				tls.CurveP384,
				tls.CurveP521,
				tls.X25519MLKEM768,
			},
			CipherSuites: []uint16{
				tls.TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
				tls.TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
				tls.TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
				tls.TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
				tls.TLS_RSA_WITH_AES_128_GCM_SHA256,
				tls.TLS_RSA_WITH_AES_256_GCM_SHA384,
			},
		},
	}

	support.Infof("starting server on %s", srv.Addr)
	err = srv.ListenAndServeTLS(server_config.Cert.CertFile, server_config.Cert.KeyFile)
	if err != nil {
		support.Errorf("Error starting server: %v", err)
	}
}

// Generate a list of the end-points that the server provides.
func syntax(w http.ResponseWriter, r *http.Request) {
	fmt.Fprintf(w, "checkin\n")
	fmt.Fprintf(w, "update\n")
	support.LogAccess(r, http.StatusOK)
}

// Provide robots.txt
func robots(w http.ResponseWriter, r *http.Request) {
	fmt.Fprintf(w, "User-agent: *\n")
	fmt.Fprintf(w, "Disallow: /\n")
	support.LogAccess(r, http.StatusOK)
}

// Accept a status message from the logger client (which should list all of the files on the logger,
// along with other status information like the uptime, firmware version, etc.).  The server responds
// with HTTP 200 (OK) if the status message parses according to the definition in api/api.go,
// and HTTP 400 (Bad Request) if the body of the message fails to read or convert.  Any response should
// be used by the client to indicate that the server exists.
// TODO: Use the status information to update a local dB of logger status, health, etc.
func status_updates(w http.ResponseWriter, r *http.Request) {
	var body []byte
	var err error
	var status api.Status

	if body, err = io.ReadAll(r.Body); err != nil {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: failed to read POST body component: %s\n", err)
		w.WriteHeader(http.StatusBadRequest)
		return
	}
	r.Body.Close()

	if err = json.Unmarshal(body, &status); err != nil {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: failed to unmarshall request: %s\n", err)
		support.Errorf("API: body was |%s|\n", body)
		w.WriteHeader(http.StatusBadRequest)
		return
	}

	support.Infof("CHECKIN: status update from logger with firmware %s, command processor %s, total %d files of %d bytes.\n",
		status.Versions.Firmware, status.Versions.CommandProcessor, status.Files.Count, status.Files.Size)

	support.LogAccess(r, http.StatusOK)
}

// Accept a file transfer from the logger client (which should contain a binary-encoded body
// with the WIBL raw file).  The client must specify the Content-Length header, the Digest header
// (with the MD5 hash of the contents of the body of the request), and the Authentication header
// with type "Basic" and the upload token specified by the server's operator when the logger was
// configured as a (very simple, and not terribly secure, identification mechanism).  The server
// responds with a JSON body containing only a "status" tag with either "success" or "failure" as
// appropriate.
func file_transfer(w http.ResponseWriter, r *http.Request) {
	var body []byte
	var err error
	var result api.TransferResult

	if debug_logging {
		support.Debugf("TRANS: File transfer request with headers:\n")
		for k, v := range r.Header {
			if k == "Authorization" {
				support.Debugf("TRANS:    %s = ************************************************************************************************************\n", k)
			} else {
				support.Debugf("TRANS:    %s = %s\n", k, v)
			}
		}
	}

	contentLengthStr := r.Header.Get("Content-Length")
	if contentLengthStr == "" {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: received empty Content-Length header\n")
		w.WriteHeader(http.StatusBadRequest)
		return
	}

	contentLength, err := strconv.ParseInt(contentLengthStr, 10, 64)
	if err != nil {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: received unvalid Content-Length header: %s\n", contentLengthStr)
		w.WriteHeader(http.StatusBadRequest)
		return
	}

	if contentLength > server_config.API.MaxUploadMB {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: Content-Length '%s' is too large.\n", contentLengthStr)
		w.WriteHeader(http.StatusBadRequest)
		return
	}

	if body, err = io.ReadAll(r.Body); err != nil {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: failed to read file body from POST: %s.\n", err)
		w.WriteHeader(http.StatusBadRequest)
		return
	}
	r.Body.Close()

	support.Debugf("TRANS: File from logger with %d bytes in body.\n", len(body))

	md5digest := r.Header.Get("Digest")
	if len(md5digest) == 0 {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: no digest in headers for file transfer.\n")
		w.WriteHeader(http.StatusBadRequest)
		return
	} else {
		md5digest = strings.ToUpper(strings.Split(md5digest, "=")[1])
	}
	md5hash := fmt.Sprintf("%X", md5.Sum(body))
	if md5hash != md5digest {
		support.LogAccess(r, http.StatusBadRequest)
		support.Errorf("API: recomputed MD5 digest doesn't match that sent from logger (%s != %s).\n",
			md5digest, md5hash)
		result.Status = "failure"
	} else {
		support.Infof("TRANS: successful recomputation of MD5 hash for transmitted contents.\n")
		result.Status = "success"
		// The files from the logger have a standard name ("wibl-raw.X") and therefore we need to adjust
		// the name here to make sure that we don't stamp all over another logger's output when we upload
		// to the S3 bucket.
		file_uuid, err := uuid.NewUUID()
		if err != nil {
			support.LogAccess(r, http.StatusBadRequest)
			support.Errorf("TRANS: Failed to generate file UUID: %v", err)
			w.WriteHeader(http.StatusBadRequest)
			return
		}

		var service cloud.CloudInterface
		switch server_config.Cloud.Provider {
		case "debug":
			service = new(cloud.LocalInterface)
		case "aws":
			service = new(cloud.AWSInterface)
		default:
			support.LogAccess(r, http.StatusInternalServerError)
			support.Errorf("TRANS: cloud provider not known (configuration issue).\n")
			w.WriteHeader(http.StatusInternalServerError)
			return
		}

		if err := service.Configure(server_config); err != nil {
			support.LogAccess(r, http.StatusInternalServerError)
			support.Errorf("TRANS: failed to configure cloud interface.")
			w.WriteHeader(http.StatusInternalServerError)
			return
		}
		meta := cloud.ObjectDescription{
			Destination: server_config.AWS.UploadBucket,
			Filename:    file_uuid.String() + ".wibl",
			FileSize:    len(body),
		}
		if exists, err := service.DestinationExists(meta); err != nil {
			support.LogAccess(r, http.StatusInternalServerError)
			support.Errorf("TRANS: BucketExists failed: %v", err)
			w.WriteHeader(http.StatusInternalServerError)
			return
		} else if !exists {
			support.LogAccess(r, http.StatusInternalServerError)
			support.Errorf("TRANS: Upload bucket does not exist - check config: %v", err)
			w.WriteHeader(http.StatusInternalServerError)
			return
		}
		if err = service.UploadFile(meta, body); err != nil {
			support.LogAccess(r, http.StatusInternalServerError)
			support.Errorf("TRANS: Upload to bucket %v failed: %v", server_config.AWS.UploadBucket, err)
			w.WriteHeader(http.StatusInternalServerError)
			return
		}
		if err = service.PublishNotification(server_config.AWS.SNSTopic, meta); err != nil {
			support.LogAccess(r, http.StatusInternalServerError)
			support.Errorf("TRANS: Failed to notify SNS topic of converted file: %v", err)
			w.WriteHeader(http.StatusInternalServerError)
			return
		}
	}
	w.Header().Set("Content-Type", "application/json")
	var result_string []byte
	if result_string, err = json.Marshal(result); err != nil {
		support.Errorf("API: failed to marshal response as JSON for file upload: %s\n", err)
		return
	}

	support.Debugf("TRANS: sending |%s| to logger as response.\n", result_string)

	w.Write(result_string)
	support.LogAccess(r, http.StatusOK)
}
