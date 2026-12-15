/*! \file SerialCommandWiFi.cpp
 * \brief Command handlers for WiFi, web server, upload, and authorisation configuration
 *
 * The logger takes commands on the serial input line from the user application (or
 * the user if it's connected to a terminal), or over the WiFi interface.  See SerialCommand.h
 * for the overall structure of the command processor.
 *
 * Copyright (c) 2026, University of New Hampshire, Center for Coastal and Ocean Mapping.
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

#include <ctime>
#include <Arduino.h>
#include "ArduinoJson.h"
#include "WiFiAdapter.h"
#include "SerialCommand.h"
#include "IncrementalBuffer.h"
#include "Configuration.h"
#include "HeapMonitor.h"
#include "NVMFile.h"
#include "IMULogger.h"
#include "DataMetrics.h"
#include "Status.h"
#include "CommandParsing.h"

/// Specify the SSID string to use for the WiFi interface.  The first word of the parameters has to be
/// "ap" or "station" to say which SSID is being set, and the rest of the string (which can contain spaces)
/// is the SSID, which must be between 1 and 32 characters long.
///
/// \param params   String containing "ap" or "station", and the SSID to use for the WiFi, when activated
/// \param src      Stream by which the command arrived

void SerialCommand::SetWiFiSSID(String const& params, CommandSource src)
{
    String ssid;
    String which(cmdparse::FirstWord(params, ssid));
    logger::Configuration::WiFi mode;
    if (which == "ap") {
        mode = logger::Configuration::ACCESSPOINT;
    } else if (which == "station") {
        mode = logger::Configuration::STATION;
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi SSID must specify 'ap' or 'station' as first parameter.\n");
        return;
    }
    if (ssid.length() < 1 || ssid.length() > 32) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi SSID must be in range [1,32] characters.\n");
        return;
    }
    logger::LoggerConfig.SetWiFiSSID(mode, ssid);
    ConfirmChange(src, "INFO: WiFi SSID set.\n", true);
}

/// Report the SSID for the WiFi on the output channel(s)
///
/// \param src      Stream by which the command arrived

void SerialCommand::GetWiFiSSID(CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
        return;
    }
    String ap_ssid, station_ssid;
    logger::LoggerConfig.GetWiFiCreds(logger::Configuration::ACCESSPOINT, &ap_ssid, nullptr);
    logger::LoggerConfig.GetWiFiCreds(logger::Configuration::STATION, &station_ssid, nullptr);
    EmitMessage("WiFi AP SSID: " + ap_ssid + "\n", src);
    EmitMessage("WiFi Station SSID: " + station_ssid + "\n", src);
}

/// Specify the password to use for clients attempting to connect to the WiFi access
/// point offered by the module.
///
/// \param params   String containing "ap" or "station", and the pre-shared password to expect from the client
/// \param src      Stream by which the command arrived

void SerialCommand::SetWiFiPassword(String const& params, CommandSource src)
{
    String password;
    String which(cmdparse::FirstWord(params, password));
    logger::Configuration::WiFi mode;
    if (which == "ap") {
        mode = logger::Configuration::ACCESSPOINT;
    } else if (which == "station") {
        mode = logger::Configuration::STATION;
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi password must specify 'ap' or 'station' as first parameter.\n");
        return;
    }
    if (password.length() < 8 || password.length() > 64) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi password must be in range [8,64] characters.\n");
        return;
    }
    logger::LoggerConfig.SetWiFiPassword(mode, password);
    ConfirmChange(src, "INFO: WiFi password set.\n", true);
}

/// Report the pre-shared password for the WiFi access point.
///
/// \param src      Stream by which the command arrived

void SerialCommand::GetWiFiPassword(CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
        return;
    }
    String ap_password, station_password;
    logger::LoggerConfig.GetWiFiCreds(logger::Configuration::ACCESSPOINT, nullptr, &ap_password);
    logger::LoggerConfig.GetWiFiCreds(logger::Configuration::STATION, nullptr, &station_password);
    EmitMessage("WiFi AP Password: " + ap_password + "\n", src);
    EmitMessage("WiFi Station Password: " + station_password + "\n", src);
}

/// Set the mDNS responder name for the WiFi system
///
/// \param params   String containing the remainder of the parameters from the command
/// \param src      Stream by which the command arrived

void SerialCommand::SetMDNSName(String const& params, CommandSource src)
{
    if (params.length() < 2) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: mDNS responder name must be two or more characters.\n");
        return;
    }
    logger::LoggerConfig.SetMDNSName(params);
    ConfirmChange(src, "INFO: mDNS responder name set.\n", true);
}

/// Report the mDNS responder name for the WiFi system
///
/// \param src  Stream by which the command arrived

void SerialCommand::GetMDNSName(CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
    } else {
        EmitMessage("WiFi mDNS responder name: " + logger::LoggerConfig.GetMDNSName() + "\n", src);
    }
}

/// Turn the WiFi interface on and off, as required by the user
///
/// \param  command     The remnant of the command string from the user
/// \param  src     Stream by which the command arrived

void SerialCommand::ManageWireless(String const& command, CommandSource src)
{
    if (command == "on") {
        if (src == CommandSource::SerialPort) {
            logger::HeapMonitor heap;
            Serial.printf("DBG: Before starting WiFi, heap free = %lu B\n", heap.CurrentSize());
            if (m_wifi->Startup()) {
                EmitMessage("WiFi started on ", src);
                String ip_address = logger::LoggerState.GetWiFiAddress();
                EmitMessage(ip_address + "\n", src);
                Serial.printf("DBG: After WiFi startup, heap free = %lu B, delta = %lu B\n", heap.CurrentSize(), heap.DeltaSinceLast());

                // As on boot, the services that need the network come up with it.
                if (logger::LoggerConfig.IsEnabled(logger::Configuration::UDPBRIDGE) && m_bridge == nullptr) {
                    m_bridge = new nmea::N0183::PointBridge();
                    Serial.printf("DBG: After UDP bridge start, heap free = %lu B, delta = %lu B\n", heap.CurrentSize(), heap.DeltaSinceLast());
                }
                if (logger::LoggerConfig.IsEnabled(logger::Configuration::UPLOADS) && m_uploadManager == nullptr) {
                    m_uploadManager = new net::UploadManager(m_logManager);
                    Serial.printf("DBG: After UploadManager start, heap free = %lu B, delta = %lu B\n", heap.CurrentSize(), heap.DeltaSinceLast());
                }
            } else {
                Serial.println("ERR: WiFi startup failed");
            }
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "ERR: manual wireless startup can only be done on serial line.\n");
            return;
        }
    } else if (command == "off") {
        if (src == CommandSource::SerialPort) {
            logger::HeapMonitor heap;
            Serial.printf("DBG: Before stopping WiFi, heap free = %lu B\n", heap.CurrentSize());
            // If we have the UDP bridge up, or the upload system running, we should stop those before taking
            // down the WiFi.
            if (m_bridge != nullptr) {
                delete m_bridge;
                m_bridge = nullptr;
                Serial.printf("DBG: After UDP bridge stopped, heap free = %lu B, delta = %lu B\n", heap.CurrentSize(), heap.DeltaSinceLast());
            }
            if (m_uploadManager != nullptr) {
                delete m_uploadManager;
                m_uploadManager = nullptr;
                Serial.printf("DBG: After UploadManager stopped, heap free = %lu B, delta = %lu B\n", heap.CurrentSize(), heap.DeltaSinceLast());
            }
            m_wifi->Shutdown();
            Serial.println("WiFi stopped.");
            Serial.printf("DBG: After WiFi stopped, heap free = %lu B, delta = %lu B\n", heap.CurrentSize(), heap.DeltaSinceLast());
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "ERR: manual wireless shutdown can only be done on serial line.\n");
            return;
        }
    } else if (command == "accesspoint") {
        m_wifi->SetWirelessMode(WiFiAdapter::WirelessMode::ADAPTER_SOFTAP);
        logger::LoggerState.SetWiFiStatus(logger::RunningState::TimePoint::CURRENT, "AP-Enabled");
    } else if (command == "station") {
        m_wifi->SetWirelessMode(WiFiAdapter::WirelessMode::ADAPTER_STATION);
        logger::LoggerState.SetWiFiStatus(logger::RunningState::TimePoint::CURRENT, "Station-Enabled");    
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: wireless management command not recognised.\n");
        return;
    }
    ConfirmChange(src);
}

void SerialCommand::ReportWebserverConfig(CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
        return;
    }
    bool enable = logger::LoggerConfig.IsEnabled(logger::Configuration::WEBSERVER);
    uint32_t station_delay, station_retries, station_timeout;
    logger::LoggerConfig.GetWiFiJoinParams(&station_retries, &station_delay, &station_timeout);
    EmitMessage(String("Webserver is ") + (enable ? "on" : "off") +
        " with connection delay " + station_delay +
        ", connection timeout " + station_timeout +
        ", and " + station_retries + " retries.\n", src);
}

/// Set up the configuration for the webserver started by the logger, including timeouts
/// for station bring-up and retries for joining an existing network before reverting to
/// "safe" mode, bringing up a soft access point.
///
/// The command is "on" or "off", optionally followed by all three of the delay between join tries (1-600 seconds),
/// the number of retries (1-100), and the timeout for a join attempt (1-60 seconds).  If the join parameters are
/// not given, the existing ones are kept.
///
/// \param params String containing "on" or "off", and optionally delay, retries, and timeout
/// \param src    Stream by which the command arrived
/// \return N/A

void SerialCommand::ConfigureWebserver(String const& params, CommandSource src)
{
    bool state;
    String rest;
    String keyword(cmdparse::FirstWord(params, rest));

    if (!cmdparse::ParseOnOff(keyword, state)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver can be configured 'on' or 'off' on boot only.\n");
        return;
    }
    if (rest.length() > 0) {
        const uint32_t limits[3] = { 600, 100, 60 };   // delay, retries, timeout
        uint32_t values[3];
        for (int i = 0; i < 3; ++i) {
            String tail;
            String number(cmdparse::FirstWord(rest, tail));
            rest = tail;
            if (!cmdparse::ParseUInt(number, values[i], 1, 0xFFFFFFFFUL)) {
                Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver parameters must be non-zero integers: delay retries timeout.\n");
                return;
            }
            if (values[i] > limits[i]) {
                Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver parameters out of range.\n");
                return;
            }
        }
        if (rest.length() > 0) {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver parameters must be non-zero integers: delay retries timeout.\n");
            return;
        }
        logger::LoggerConfig.SetWiFiJoinParams(values[1], values[0], values[2]);
    }
    logger::LoggerConfig.Enable(logger::Configuration::WEBSERVER, state);
    ConfirmChange(src, "INFO: webserver configuration set; remember to reboot to have this take effect.\n");
}

/// Get and report the upload authorisation stored in the logger (if it exists).  This is used to handshake
/// with the upload server if the logger is sending data directly over WiFi to the outside world.  The token and
/// the certificate are reported separately, so that it's clear which is set.  On the serial interface, it's an
/// error if neither is set.  On the WiFi interface, the response is always the token and then the certificate
/// as two messages (which the web page expects), with an empty message for any that is not set.
///
/// @param src  CommandSource channel on which the command was received
/// @return N/A

void SerialCommand::GetAuthorisation(CommandSource src)
{
    String token, cert;
    logger::LoggerConfig.GetUploadAuth(&token, &cert);
    bool have_token = (token.length() != 0 && token != "NOTSET");
    bool have_cert = (cert.length() != 0 && cert != "NOTSET");

    if (src == CommandSource::WirelessPort) {
        EmitMessage(have_token ? token : String(""), src);
        EmitMessage(have_cert ? cert : String(""), src);
        return;
    }
    if (!have_token && !have_cert) {
        EmitMessage("ERR: no upload authorisation stored on logger to report.\n", src);
        return;
    }
    EmitMessage(have_token ? "Upload token: |" + token + "|\n" : String("Upload token: not set\n"), src);
    EmitMessage(have_cert ? "Upload cert: |" + cert + "|\n" : String("Upload cert: not set\n"), src);
}

/// Set the upload authorisation info (used for handshakes with the upload server if the logger is sending
/// data directly to the outside world).  The first word must be "token" or "cert", and the rest of the string
/// (which must not be empty) is the value.  The firmware does no validation on the info, except in that
/// it has to be ASCII-encoded, and just stores what's provided.  On success, the code issues a
/// GetAuthorisation() so that the user has positive confirmation that the update was done.
///
/// @param data    String to store in the NVM for uploads
/// @param src      CommandSource channel on which the command was received.
/// @return N/A

void SerialCommand::SetAuthorisation(String const& data, CommandSource src)
{
    String value;
    String which(cmdparse::FirstWord(data, value));
    if (which != "token" && which != "cert") {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: auth command must contain 'token' or 'cert' as first element.\n");
        return;
    }
    if (value.length() == 0) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: auth " + which + " requires a value.\n");
        return;
    }
    if (which == "token") {
        logger::LoggerConfig.SetUploadAuth(&value, nullptr);
    } else {
        logger::LoggerConfig.SetUploadAuth(nullptr, &value);
    }
    GetAuthorisation(src);
}

void SerialCommand::ReportUploadConfig(CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
        return;
    }
    logger::Configuration::UploadParams params;
    logger::LoggerConfig.GetUploadParams(&params);
    EmitMessage(String("Upload is ") +
        (logger::LoggerConfig.IsEnabled(logger::Configuration::Enables::UPLOADS) ? "on" : "off") +
        " with URL " + params.url() +
        ", connection timeout " + params.timeout + "s" +
        ", upload interval " + params.interval + "s" +
        ", and upload duration " + params.duration + "s\n", src);
}

/// Configure the automatic upload of data files.  The command is either "on" or "off" on its own, which only
/// changes whether uploads are enabled, or the upload specification: server address, port, connection timeout,
/// upload interval, and upload duration (the last three in seconds, as positive numbers), which sets the parameters
/// but leaves the enable state alone.  Preceding the specification with "on" sets the parameters and enables
/// uploads in one step.  The words "on" and "off" are only recognised as the first word of the command, so
/// server addresses starting with those letters are not a problem.
///
/// \param command   String containing the remainder of the command
/// \param src       Stream by which the command arrived

void SerialCommand::ConfigureUpload(String const& command, CommandSource src)
{
    bool state;
    String spec;
    bool enable_with_spec = false;

    if (cmdparse::ParseOnOff(cmdparse::FirstWord(command, spec), state)) {
        if (spec.length() == 0) {
            // Change of upload enable state only
            logger::LoggerConfig.Enable(logger::Configuration::Enables::UPLOADS, state);
            ConfirmChange(src, "INFO: upload configuration set; remember to reboot to have this take effect.\n");
            return;
        }
        if (!state) {
            // If the command is "upload off", we don't expect further parameters.
            EmitMessage("WARN: upload off should have no additional parameters (but upload is disabled).\n", src);
            logger::LoggerConfig.Enable(logger::Configuration::Enables::UPLOADS, false);
            return;
        }
        enable_with_spec = true;
    } else {
        spec = command;
    }

    // The specification has exactly five components, which need to be valid, although we can't do much
    // about the address.
    String addr, rest(spec), tail;
    String fields[4];
    addr = cmdparse::FirstWord(rest, tail);
    rest = tail;
    for (int i = 0; i < 4; ++i) {
        fields[i] = cmdparse::FirstWord(rest, tail);
        rest = tail;
    }
    uint32_t port_value;
    float timeout_value, interval_value, duration_value;
    if (addr.length() == 0 || rest.length() > 0 ||
        !cmdparse::ParseUInt(fields[0], port_value, 1, 65535) ||
        !cmdparse::ParsePositiveFloat(fields[1], timeout_value) ||
        !cmdparse::ParsePositiveFloat(fields[2], interval_value) ||
        !cmdparse::ParsePositiveFloat(fields[3], duration_value)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: malformed upload specification; see syntax for details.\n");
        return;
    }
    logger::Configuration::UploadParams upload_params{
        addr, static_cast<uint16_t>(port_value),
        interval_value,
        duration_value,
        timeout_value
    };
    logger::LoggerConfig.SetUploadParams(upload_params);
    if (enable_with_spec) {
        logger::LoggerConfig.Enable(logger::Configuration::Enables::UPLOADS, true);
    }
    ConfirmChange(src, "INFO: upload configuration set; remember to reboot to have this take effect.\n");
}
