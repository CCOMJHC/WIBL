/*! \file SerialCommand.cpp
 * \brief Implementation for command line processing for the application: construction, polling, and output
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

const uint32_t CommandMajorVersion = 1;
const uint32_t CommandMinorVersion = 4;
const uint32_t CommandPatchVersion = 3;

/// Default constructor for the SerialCommand object.  This stores the pointers for the logger and
/// status LED controllers for reference, creates the WiFi adapter (starting it, and the optional UDP bridge
/// and auto-upload manager, if the web server is enabled in the configuration).
///
/// \param CANLogger    Pointer to the NMEA2000 data source
/// \param serialLogger Pointer to the NMEA0183 data source
/// \param logManager   Pointer to the object used to access the log files
/// \param led          Pointer to the status LED controller object

SerialCommand::SerialCommand(nmea::N2000::Logger *CANLogger,
                             nmea::N0183::Logger *serialLogger,
                             gnss::Logger *gnssLogger,
                             imu::Logger *imuLogger,
                             logger::Manager *logManager,
                             StatusLED *led)
: m_CANLogger(CANLogger), m_serialLogger(serialLogger), m_bridge(nullptr),
  m_gnssLogger(gnssLogger), m_imuLogger(imuLogger), m_uploadManager(nullptr),
  m_logManager(logManager), m_led(led), m_wifi(nullptr), m_serialBuffer(1024), m_echoOn(true), m_passThrough(false), m_serialOverflow(false)
{
    logger::HeapMonitor heap;

    Serial.printf("DBG: Before SerialCommand setup, heap free = %ld B\n", heap.CurrentSize());

    // WiFi always gets created, since we'll need it eventually to get data off.  The only question is
    // whether it gets started when the system first somes up or not.
    m_wifi = WiFiAdapterFactory::Create(logManager);

    Serial.printf("DBG: After WiFi interface create, heap free = %ld B, delta = %ld B\n",
        heap.CurrentSize(), heap.DeltaSinceLast());
    if (logger::LoggerConfig.IsEnabled(logger::Configuration::WEBSERVER)) {
        if (m_wifi->Startup()) {
            Serial.printf("DBG: After WiFi interface start, heap free = %ld B, delta = %ld B\n",
                heap.CurrentSize(), heap.DeltaSinceLast());
            if (logger::LoggerConfig.IsEnabled(logger::Configuration::UDPBRIDGE)) {
                m_bridge = new nmea::N0183::PointBridge();
                Serial.printf("DBG: After UDP bridge start, heap free = %ld B, delta = %ld B\n",
                    heap.CurrentSize(), heap.DeltaSinceLast());
            } else {
                m_bridge = nullptr;
            }
            if (logger::LoggerConfig.IsEnabled(logger::Configuration::UPLOADS)) {
                m_uploadManager = new net::UploadManager(m_logManager);
                Serial.printf("DBG: After UploadManager start, heap free = %ld B, delta = %ld B\n",
                    heap.CurrentSize(), heap.DeltaSinceLast());
            } else {
                m_uploadManager = nullptr;
            }
        } else {
            Serial.printf("ERR: Failed to start WiFi interface.\n");
        }
    }
}

/// Default destructor for the SerialCommand object.  This deallocates the WiFi adapter, the UDP bridge,
/// and the upload manager (which will force a disconnect).  Note that the pointer references for the logger and status LED
/// objects are not deallocated.

SerialCommand::~SerialCommand()
{
    delete m_uploadManager;
    delete m_bridge;
    delete m_wifi;
}

/// Generate a string representation of the version information for the
/// command processor.
///
/// \return String for the version information

String SerialCommand::SoftwareVersion(void)
{
    char buffer[32];
    snprintf(buffer, 32, "%ld.%ld.%ld", CommandMajorVersion, CommandMinorVersion, CommandPatchVersion);
    return String(buffer);
}

/// User-level routine to get commands from any number of sources, and attempt to execute
/// them.  The system uses the Serial input by default, but will also check for commands from the
/// WiFi web server if there is a client connected.
///
/// This routine has to be executed regularly to keep the processing rate going, since commands
/// will be ignored if this code does not run.  Running this periodically in the loop() is appropriate.

void SerialCommand::ProcessCommand(void)
{
    // Take a limited number of characters at a time, and stop at the end of a command, so that this doesn't
    // block the rest of the system, but still keeps up with the serial input (which has a small buffer, and
    // therefore overruns if it is only read one character per pass through the main loop).
    for (int budget = 128; budget > 0 && Serial.available() > 0; --budget) {
        int c = Serial.read();
        if (m_echoOn) Serial.printf("%c", c);
        if (c == '\b') {
            // Delete (or at least backspace) character
            m_serialBuffer.RemoveLastCharacter();
        } else if (!m_serialBuffer.AddCharacter(c)) {
            m_serialOverflow = true;
        }
        if (c == '\n') {
            String cmd(m_serialBuffer.Contents());
            m_serialBuffer.Reset();
            bool overflow = m_serialOverflow;
            m_serialOverflow = false;
            if (m_passThrough) {
                String trimmed(cmd);
                trimmed.trim();
                if (trimmed == "passthrough") {
                    ConfigurePassthrough("off", CommandSource::SerialPort);
                } else {
                    Serial1.print(cmd);
                }
            } else if (overflow) {
                // Executing the start of a long command would be worse than useless, so drop it
                Serial.printf("ERR: command too long (the maximum is %d characters); ignored.\n", m_serialBuffer.MaxLength() - 2);
            } else {
                cmd.trim();
                Execute(cmd, CommandSource::SerialPort);
            }
            break;
        }
    }
    m_wifi->RunLoop();
    String cmd = m_wifi->ReceivedString();
    if (cmd.length() != 0) {
        cmd.trim();
        Execute(cmd, CommandSource::WirelessPort);
        m_wifi->TransmitMessages();
    }
    if (m_uploadManager != nullptr) {
        m_uploadManager->UploadCycle();
    }
}

/// Provide an external interface to the shutdown HCF so that we log the fact that the emergency
/// power has been activated, and therefore the system is going down.

void SerialCommand::EmergencyStop(void)
{
    Serial.println("WARN: Emergency power activated, shutting down.");
    m_logManager->Syslog("warning: emergency power activated, shutting down.");
    Shutdown(CommandSource::SerialPort);
}

/// Generate a message on the output stream associated with the source given.
///
/// \param  msg     Message to output
/// \param  src     Source of the input command that generated this message

void SerialCommand::EmitMessage(String const& msg, CommandSource src)
{
    switch (src) {
        case CommandSource::SerialPort:
            Serial.print(msg);
            break;
        case CommandSource::WirelessPort:
            m_wifi->AddMessage(msg);
            break;
        default:
            Serial.println("ERR: command source not recognised.");
            break;
    }
}

/// Generate a constant message on the output stream associated with the source given.  On the
/// serial interface, this avoids having to make a heap copy of the string.
///
/// \param  msg     Message to output
/// \param  src     Source of the input command that generated this message

void SerialCommand::EmitMessage(char const *msg, CommandSource src)
{
    switch (src) {
        case CommandSource::SerialPort:
            Serial.print(msg);
            break;
        case CommandSource::WirelessPort:
            m_wifi->AddMessage(String(msg));
            break;
        default:
            Serial.println("ERR: command source not recognised.");
            break;
    }
}

/// Report an error to the source of the command, and, if the source is the WiFi interface, set the
/// status code for the response so that the client knows that the command failed.
///
/// \param src      Source of the input command that generated the error
/// \param code     HTTP status code to use if the source is WiFi
/// \param msg      Message describing the error

void SerialCommand::Fail(CommandSource src, WiFiAdapter::HTTPReturnCodes code, String const& msg)
{
    EmitMessage(msg, src);
    if (src == CommandSource::WirelessPort) {
        m_wifi->SetStatusCode(code);
    }
}

void SerialCommand::Fail(CommandSource src, WiFiAdapter::HTTPReturnCodes code, char const *msg)
{
    EmitMessage(msg, src);
    if (src == CommandSource::WirelessPort) {
        m_wifi->SetStatusCode(code);
    }
}

/// Confirm to the source of the command that a configuration change was accepted.  A client on the
/// WiFi interface gets the current configuration (as JSON) so that it can update its display, while
/// a human on the serial interface gets a short message (if one is provided).
///
/// \param src          Source of the input command that changed the configuration
/// \param serial_msg   Confirmation message for the serial interface, or nullptr for no message
/// \param secure       Flag: true if the WiFi response should include credentials

void SerialCommand::ConfirmChange(CommandSource src, char const *serial_msg, bool secure)
{
    if (src == CommandSource::WirelessPort) {
        if (secure) {
            ReportSecureConfiguration(src);
        } else {
            ReportConfiguration(src);
        }
    } else if (serial_msg != nullptr) {
        EmitMessage(serial_msg, src);
    }
}

/// Generate a message on the output stream associated with the given source, with
/// the message in JSON format.  This often happens with metadata, configuration,
/// and status information.  The code decodes the JSON, which de facto validates
/// the JSON string.  If the string can't be decoded, then a JSON document with an "error" element is sent
/// instead (and, on WiFi, the status code for the response is set to bad request).
///
/// @param source   JSON document, stringified.
/// @param chan     Input channel on which the command arrived
/// @return True if the deserialisation worked; false on error

bool SerialCommand::EmitJSON(String const& source, CommandSource chan)
{
    if (source.length() == 0) {
        EmitMessage("No data in JSON.\n", chan);
        return false;
    }
    bool ok;
    EmitJSON(logger::status::GenerateJSON(source, &ok), chan);
    if (!ok && chan == CommandSource::WirelessPort) {
        m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
    }
    return ok;
}

/// Generate a message on the output stream associated with the given source, with
/// the message in JSON format.
///
/// @param json   JSON document
/// @param src    Input channel on which the command arrived

void SerialCommand::EmitJSON(JsonDocument && json, CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        serializeJsonPretty(json, Serial);
        Serial.println();
    } else if (src == CommandSource::WirelessPort) {
        m_wifi->SetMessage(std::move(json));
    } else {
        Serial.println("ERR: command source not recognised.");
    }
}
