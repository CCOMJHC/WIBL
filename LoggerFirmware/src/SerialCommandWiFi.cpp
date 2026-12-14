/*! \file SerialCommandWiFi.cpp
 * \brief Command handlers for WiFi, web server, upload, and authorisation configuration
 *
 * The logger takes commands on the serial input line from the user application (or
 * the user if it's connected to a terminal), or over the WiFi interface.  See SerialCommand.h
 * for the overall structure of the command processor.
 *
 * Copyright (c) 2019, University of New Hampshire, Center for Coastal and Ocean Mapping.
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

/// Specify the SSID string to use for the WiFi interface.
///
/// \param ssid SSID to use for the WiFi, when activated

void SerialCommand::SetWiFiSSID(String const& params, CommandSource src)
{
    int position = params.indexOf(" ") + 1;
    String ssid = params.substring(position);
    if (params.startsWith("ap")) {
        logger::LoggerConfig.SetWiFiSSID(logger::Configuration::ACCESSPOINT, ssid);
    } else if (params.startsWith("station")) {
        logger::LoggerConfig.SetWiFiSSID(logger::Configuration::STATION, ssid);
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi SSID must specify 'ap' or 'station' as first parameter.\n");
        return;
    }
    ConfirmChange(src, nullptr, true);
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
/// \param password Pre-shared password to expect from the client

void SerialCommand::SetWiFiPassword(String const& params, CommandSource src)
{
    int position = params.indexOf(" ") + 1;
    String password = params.substring(position);
    if (password.length() < 8 || password.length() > 64) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi password must be in range [8,64] characters.\n");
        return;
    }
    if (params.startsWith("ap")) {
        logger::LoggerConfig.SetWiFiPassword(logger::Configuration::ACCESSPOINT, password);
    } else if (params.startsWith("station")) {
        logger::LoggerConfig.SetWiFiPassword(logger::Configuration::STATION, password);
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: WiFi password must specify 'ap' or 'station' as first parameter.\n");
        return;
    }
    ConfirmChange(src, nullptr, true);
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
    ConfirmChange(src, nullptr, true);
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
            Serial.printf("DBG: Before starting WiFi, heap free = %ld B\n", heap.CurrentSize());
            if (m_wifi->Startup()) {
                EmitMessage("WiFi started on ", src);
                String ip_address = logger::LoggerState.GetWiFiAddress();
                EmitMessage(ip_address + "\n", src);
                Serial.printf("DBG: After WiFi startup, heap fee = %ld B, delta = %ld B\n", heap.CurrentSize(), heap.DeltaSinceLast());
                
                if (logger::LoggerConfig.IsEnabled(logger::Configuration::UDPBRIDGE)) {
                    if (m_bridge == nullptr)
                        m_bridge = new nmea::N0183::PointBridge();
                    Serial.printf("DBG: After UDP bridge start, heap free = %ld B, delta = %ld B\n", heap.CurrentSize(), heap.DeltaSinceLast());
                } else {
                    m_bridge = nullptr;
                }
            } else {
                Serial.println("ERR: WiFi startup failed");
            }
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "ERR: manual wireless startup can only be done on serial line.");
            return;
        }
    } else if (command == "off") {
        if (src == CommandSource::SerialPort) {
            logger::HeapMonitor heap;
            Serial.printf("DBG: Before stopping WiFi, heap free = %ld B\n", heap.CurrentSize());

            m_wifi->Shutdown();
            Serial.println("WiFi stopped.");
            Serial.printf("DBG: After WiFi stopped, heap free = %ld B, delta = %ld B\n", heap.CurrentSize(), heap.DeltaSinceLast());
            if (m_bridge != nullptr) {
                delete m_bridge;
                m_bridge = nullptr;
                Serial.printf("DBG: After UDP bridge stopped, heap free = %ld B, delta = %ld B\n", heap.CurrentSize(), heap.DeltaSinceLast());
            }
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "ERR: manual wireless shutdown can only be done on serial line.");
            return;
        }
    } else if (command == "accesspoint") {
        m_wifi->SetWirelessMode(WiFiAdapter::WirelessMode::ADAPTER_SOFTAP);
        logger::LoggerState.SetWiFiStatus(logger::RunningState::TimePoint::CURRENT, "AP-Enabled");
    } else if (command == "station") {
        m_wifi->SetWirelessMode(WiFiAdapter::WirelessMode::ADAPTER_STATION);
        logger::LoggerState.SetWiFiStatus(logger::RunningState::TimePoint::CURRENT, "Station-Enabled");    
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: wireless management command not recognised.");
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
/// \param params String containing the delay between join tries (seconds) and retries (int)
/// \return N/A

void SerialCommand::ConfigureWebserver(String const& params, CommandSource src)
{
    bool state;

    // Configuring the web-server into debug mode is not in the public syntax list, and generally
    // isn't something that you want to do unless you really know what you're doing.  That being
    // said, it isn't forbidden...
    if (params.startsWith("debug")) {
        int action_position = params.indexOf(' ') + 1;
        String action = params.substring(action_position);
        if (action == "on") {
            m_wifi->SetVerbose(true);
        } else if (action == "off") {
            m_wifi->SetVerbose(false);
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver debug can only be set 'on' or 'off.\n");
        }
        return;
    }
    if (params.startsWith("on")) {
        state = true;
    } else if (params.startsWith("off")) {
        state = false;
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver can be configured 'on' or 'off' on boot only.\n");
        return;
    }
    int delay_position = params.indexOf(' ') + 1;
    int retries_position = params.indexOf(' ', delay_position) + 1;
    int timeout_position = params.indexOf(' ', retries_position) + 1;

    String station_delay_str = params.substring(delay_position, retries_position-1);
    String station_retries_str = params.substring(retries_position, timeout_position-1);
    String station_timeout_str = params.substring(timeout_position);
    uint32_t station_delay = station_delay_str.toInt(),
             station_retries = station_retries_str.toInt(),
             station_timeout = station_timeout_str.toInt();
    if (station_delay == 0 || station_retries == 0 || station_timeout == 0) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver parameters must be non-zero.\n");
        return;
    }
    if (station_delay > 600 || station_retries > 100 || station_timeout > 60) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: webserver parameters out of range.\n");
        return;
    }

    logger::LoggerConfig.SetWiFiJoinParams(station_retries, station_delay, station_timeout);
    logger::LoggerConfig.Enable(logger::Configuration::WEBSERVER, state);
    ConfirmChange(src);
}

/// Get and report the upload authorisation stored in the logger (if it exists).  This is used to handshake
/// with the upload server if the logger is sending data directly over WiFi to the outside world.
///
/// @param src  CommandSource channel on which the command was received
/// @return N/A

void SerialCommand::GetAuthorisation(CommandSource src)
{
    String token, cert;
    logger::LoggerConfig.GetUploadAuth(&token, &cert);
    if (token.length() == 0 || token == "NOTSET" || cert.length() == 0 || cert == "NOTSET") {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: no upload authorisation stored on logger to report.\n", src);
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "No upload authorisation stored on logger to report.");
        }
        return;
    }
    if (src == CommandSource::SerialPort) {
        EmitMessage("Upload token: |" + token + "|\n", src);
        EmitMessage("Upload cert: |" + cert + "|\n", src);
    } else {
        EmitMessage(token, src);
        EmitMessage(cert, src);
    }
}

/// Set the upload authorisation info (used for handshakes with the upload server if the logger is sending
/// data directly to the outside world).  The firmware does no validation on the info, except in that
/// it has to be ASCII-encoded, and just stores what's provided.  On success, the code issues a
/// GetAuthorisation() so that the user has positive confirmation that the update was done.
///
/// @param data    String to store in the NVM for uploads
/// @param src      CommandSource channel on which the command was received.
/// @return N/A

void SerialCommand::SetAuthorisation(String const& data, CommandSource src)
{
    if (data.startsWith("token")) {
        String token = data.substring(6);
        logger::LoggerConfig.SetUploadAuth(&token, nullptr);
    } else if (data.startsWith("cert")) {
        String cert = data.substring(5);
        logger::LoggerConfig.SetUploadAuth(nullptr, &cert);
    } else {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: auth command must contain 'token' or 'cert' as first element.\n", src);
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "auth command must contain 'token' or 'cert' as first element.");
        }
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

void SerialCommand::ConfigureUpload(String const& command, CommandSource src)
{
    if (command == "on" || command == "off") {
        // Change of upload enable state only
        bool state;
        if (command == "on") {
            state = true;
        } else {
            state = false;
        }
        logger::LoggerConfig.Enable(logger::Configuration::Enables::UPLOADS, state);
        return;
    }

    // Note that anything like "upload on x y" will drop through since the test is for equivalence above,
    // but "upload off" should just set the enable state and not expect further parameters.
    if (command.startsWith("off")) {
        // If the command is "upload off", we don't expect further parameters, so we can return early.
        EmitMessage("WARN: upload off should have no additional parameters (but upload is disabled).\n", src);
        logger::LoggerConfig.Enable(logger::Configuration::Enables::UPLOADS, false);
        return;
    }

    int addr_position = 0; // Address should be first in the command, but this helps clarity below.
    if (command.startsWith("on")) {
        // If we fell through here for a combination enable and specification, then we need to skip the
        // enable command before looking for the address.
        addr_position = command.indexOf(' ', 1) + 1;
    }
    int port_position = command.indexOf(' ', addr_position) + 1;
    int timeout_position = command.indexOf(' ', port_position) + 1;
    int interval_position = command.indexOf(' ', timeout_position) + 1;
    int duration_position = command.indexOf(' ', interval_position) + 1;

    if (port_position == 0 || timeout_position == 0 || interval_position == 0 || duration_position == 0) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: malformed upload specification; see syntax for details.\n");
        return;
    }
    String addr(command.substring(addr_position, port_position-1));
    String port(command.substring(port_position, timeout_position-1));
    String timeout(command.substring(timeout_position, interval_position-1));
    String interval(command.substring(interval_position, duration_position-1));
    String duration(command.substring(duration_position));

    // We need to check that the components of the specification are valid, although we can't do much
    // about the address.
    long port_value = port.toInt();
    float timeout_value = timeout.toFloat(),
          interval_value = interval.toFloat(),
          duration_value = duration.toFloat();
    
    if (port_value <= 0 || port_value > 65535 || timeout_value <= 0.0 || interval_value <= 0.0 || duration_value <= 0.0) {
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
    ConfirmChange(src);
}
