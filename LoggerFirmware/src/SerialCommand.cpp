/*! \file SerialCommand.cpp
 * \brief Implementation for command line processing for the application
 *
 * The logger takes commands on the serial input line from the user application (or
 * the user if it's connected to a terminal).  This code generates the implementation for executing
 * executing those commands.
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
#include "OTAUpdater.h"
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
/// status LED controllers for reference, and then generates a BLE service object.  This turns on
/// advertising for the BLE UART service, allowing for data to the sent and received over the air.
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
  m_logManager(logManager), m_led(led), m_wifi(nullptr), m_echoOn(true), m_passThrough(false)
{
    logger::HeapMonitor heap;

    Serial.printf("DBG: Before SerialCommand setup, heap free = %ld B\n", heap.CurrentSize());

    m_serialBuffer.ResetLength(1024);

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

/// Default destructor for the SerialCommand object.  This deallocates the BLE service object,
/// which will force a disconnect.  Note that the pointer references for the logger and status LED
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

/// Generate a copy of the console log (/console.log in the root directory of the attached SD card)
/// on the output serial stream, and the BLE stream if there is something connected to it.  Sending
/// things to the BLE stream can be slow since there needs to be a delay between packets to avoid
/// congestion on the stack.
///
/// \param src  Stream by which the command arrived

void SerialCommand::ReportConsoleLog(CommandSource src)
{
    switch (src) {
        case CommandSource::SerialPort:
            Serial.println("*** Current console log start.");
            m_logManager->DumpConsoleLog(Serial);
            Serial.println("*** Current console log end.");
            break;
        case CommandSource::WirelessPort:
            Serial.println("ERR: cannot stream console log to WiFi web server.");
            break;
        default:
            Serial.println("ERR: command source not recognised.");
            break;
    }
}

/// Report the version string for the current logger implementation.  This also goes out on
/// the BLE interface if there's a client connected.
///
/// \param src  Stream by which the command arrived

void SerialCommand::ReportSoftwareVersion(CommandSource src)
{
    EmitMessage(String("Firmware:          ") + logger::FirmwareVersion() + "\n", src);
    EmitMessage(String("Serialiser:        ") + Serialiser::SoftwareVersion() + "\n", src);
    EmitMessage(String("Command Processor: ") + SoftwareVersion() + "\n", src);
    EmitMessage(String("NMEA2000:          ") + nmea::N2000::Logger::SoftwareVersion() + "\n", src);
    EmitMessage(String("NMEA0183:          ") + nmea::N0183::Logger::SoftwareVersion() + "\n", src);
    EmitMessage(String("IMU:               ") + imu::Logger::SoftwareVersion() + "\n", src);
}

/// Erase one, or all, of the log files currently on the SD card.  If the string is "all", all
/// files are removed, including the current one (i.e., the logger stops, removes the file,
/// then re-starts a new one).  Otherwise the string is converted to an integer, and that
/// file is removed if it exists.  Confirmation messages are send out to serial and BLE if
/// there is a client connected.
///
/// \param filenum  String representation of the file number of the log file to remove, or "all"
/// \param src      Stream by which the command arrived

void SerialCommand::EraseLogfile(String const& filenum, CommandSource src)
{
    bool success = true;
    long file_num = -1;
    if (filenum == "all") {
        m_logManager->RemoveAllLogfiles();
    } else {
        file_num = filenum.toInt();
        if (!m_logManager->RemoveLogFile(file_num)) {
            success = false;
        }
    }
    if (success) {
        ReportCurrentStatus(src);
    } else {
        String msg = String("Failed to erase log file ") + file_num + "\n";
        if (m_wifi != nullptr) m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::NOTFOUND);
        EmitMessage(msg, src);
    }
}

/// Set the state of the status LEDs.  One or more LEDs can be associated with the logger,
/// and a set of status colours and patterns can be set by the logger as it runs to indicate
/// different conditions.  For debugging purposes, this code allows the user to set the state
/// directly.  Allowed states are "normal", "error", "initialising", and "full".
///
/// \param command  Command string for LED status to set
/// \param src      Stream by which the command arrived (unused; errors are reported on Serial)

void SerialCommand::ModifyLEDState(String const& command, CommandSource src)
{
    if (command == "normal") {
        m_led->SetStatus(StatusLED::Status::sNORMAL);
    } else if (command == "error") {
        m_led->SetStatus(StatusLED::Status::sFATAL_ERROR);
    } else if (command == "initialising") {
        m_led->SetStatus(StatusLED::Status::sINITIALISING);
    } else if (command == "full") {
        m_led->SetStatus(StatusLED::Status::sCARD_FULL);
    } else if (command == "data") {
        m_led->TriggerDataIndication();
    } else if (command == "stopped") {
        m_led->SetStatus(StatusLED::Status::sSTOPPED);
    } else {
        Serial.println("ERR: LED status command not recognised.");
    }
}

/// Report the identification string that the user set for the logger.  This is expected to be
/// a unique ID that can be used to identify the logger, but the firmware does not enforce any
/// particular structure for the string.  The output goes to the BLE UART service if there is a
/// client connected.
///
/// \param src      Stream by which the command arrived

void SerialCommand::ReportIdentificationString(CommandSource src)
{
    if (src == CommandSource::SerialPort) EmitMessage("Module identification string: ", src);
    String id;
    logger::LoggerConfig.GetIdentity(&id, nullptr);
    if (id.isEmpty()) {
        EmitMessage("UNKNOWN\n", src);
    } else {
        EmitMessage(id + "\n", src);
    }
}

/// Set the identification string for the logger.  This is expected to be a unique ID that can be
/// used to identify the logger, but the firmware does not enforce any particular structure for
/// the string, simply recording whatever is provided.  The string is persisted in non-volatile
/// memory on the board so that it is always available.
///
/// \param identifier   String to use to identify the logger

void SerialCommand::SetIdentificationString(String const& identifier, CommandSource src)
{
    logger::LoggerConfig.SetUniqueIdentity(identifier);
    if (src == CommandSource::SerialPort) {
        EmitMessage("INFO: UUID accepted.\n", src);
    } else {
        ReportConfiguration(src);
    }
}

/// Report the ship-name installed in the logger.  This is usually the actual name of the ship
/// hosting the logger, but can be "Anonymous", and if not set, reports "UNKNOWN".
///
/// @param src Channel on which to report the information
/// @return N/A

void SerialCommand::ReportShipname(CommandSource src)
{
    if (src == CommandSource::SerialPort) EmitMessage("Shipname: ", src);
    String shipname;
    logger::LoggerConfig.GetIdentity(nullptr, &shipname);
    if (shipname.isEmpty()) {
        EmitMessage("UNKNOWN\n", src);
    } else {
        EmitMessage(shipname + "\n", src);
    }
}

/// Set the ship-name.  This is usually the actual name of the ship hosting the logger, but can be
/// anything the user requires, including "Anonymous" if required.  The code simply stores what's
/// provided, and imposes no required structure on the name.  The code generates an error message if
/// the name cannot be stored for any reason (that would usually be a NVM failure), but reports
/// confirmation (configuration JSON on WiFi) on success.
///
/// @param name Name to use for the host platform
/// @param src  Channel on which to report confimation
/// @return N/A

void SerialCommand::SetShipname(String const& name, CommandSource src)
{
    logger::LoggerConfig.SetShipname(name);
   if (src == CommandSource::SerialPort) {
        EmitMessage("INFO: Shipname accepted.\n", src);
    } else {
        ReportConfiguration(src);
    }
}

/// Set up for verbose reporting of messages received by the logger from the NMEA2000 bus.  This
/// is useful only for debugging, since it generates a lot of traffic on the serial output stream.  Allowable
/// options are "on" and "off".
///
/// \param mode String with "on" or "off" and a subsystem name to configure verbose reporting mode

void SerialCommand::SetVerboseMode(String const& spec, CommandSource src)
{
    int subsys_position = spec.indexOf(' ') + 1;
    String mode = spec.substring(0, subsys_position-1);
    String subsys = spec.substring(subsys_position);
    bool verbosity;
    if (mode == "on") {
        verbosity = true;
    } else if (mode == "off") {
        verbosity = false;
    } else {
        String msg("ERR: verbosity mode |");
        msg += mode + "| not recognised.\n";
        EmitMessage(msg, src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr)
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        return;
    }
    if (subsys == "nmea0183") {
        if (m_serialLogger != nullptr) m_serialLogger->SetVerbose(verbosity);
    } else if (subsys == "nmea2000") {
        if (m_CANLogger != nullptr) m_CANLogger->SetVerbose(verbosity);
    } else if (subsys == "gnss") {
        if (m_gnssLogger != nullptr) m_gnssLogger->SetVerbose(verbosity);
    } else if (subsys == "imu") {
        if (m_imuLogger != nullptr) m_imuLogger->SetVerbose(verbosity);
    } else if (subsys == "webserver") {
        if (m_wifi != nullptr) m_wifi->SetVerbose(verbosity);
    } else if (subsys == "timestamper") {
        m_logManager->SetTimestamperVerbosity(verbosity);
    } else {
        String msg("ERR: verbose subsystem |");
        msg += subsys + "| not recognised.\n";
        EmitMessage(msg, src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr)
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
    }
}

/// Shut down the logger for safe removal of power (typically as part of the power monitoring)
/// so that the log files are completed before the power goes off.  This code shuts down the
/// current log file, and the console file, and then just busy waits for the power to go down.
///
/// \param src  Stream by which the command arrived (unused; the code does not return)

void SerialCommand::Shutdown(CommandSource src)
{
    m_logManager->CloseLogfile();
    Serial.println("INFO: Stopping under control for powerdown");
    m_logManager->Syslog("INFO: Stopping under control for powerdown.");
    m_logManager->CloseConsole();
    m_led->SetStatus(StatusLED::Status::sSTOPPED);
    while (true) {
        delay(1000);
    }
    // Intentionally never completes - this is where the code halts
    // for power-down.
}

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
        EmitMessage("ERR: WiFi SSID must specify 'ap' or 'station' as first parameter.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr)
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        return;
    }
    if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
    }
}

/// Report the SSID for the WiFi on the output channel(s)
///
/// \param src      Stream by which the command arrived

void SerialCommand::GetWiFiSSID(CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        String ap_ssid, station_ssid;
        logger::LoggerConfig.GetWiFiCreds(logger::Configuration::ACCESSPOINT, &ap_ssid, nullptr);
        logger::LoggerConfig.GetWiFiCreds(logger::Configuration::STATION, &station_ssid, nullptr);
        EmitMessage("WiFi AP SSID: " + ap_ssid + "\n", src);
        EmitMessage("WiFi Station SSID: " + station_ssid + "\n", src);
    } else if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
    } else {
        EmitMessage("ERR: command source not recognised - who are you?\n", src);
    }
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
        EmitMessage("ERR: WiFi password must be in range [8,64] characters.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    if (params.startsWith("ap")) {
        logger::LoggerConfig.SetWiFiPassword(logger::Configuration::ACCESSPOINT, password);
    } else if (params.startsWith("station")) {
        logger::LoggerConfig.SetWiFiPassword(logger::Configuration::STATION, password);
    } else {
        EmitMessage("ERR: WiFi password must specify 'ap' or 'station' as first parameter.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
    }
}

/// Report the pre-shared password for the WiFi access point.
///
/// \param src      Stream by which the command arrived

void SerialCommand::GetWiFiPassword(CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        String ap_password, station_password;
        logger::LoggerConfig.GetWiFiCreds(logger::Configuration::ACCESSPOINT, nullptr, &ap_password);
        logger::LoggerConfig.GetWiFiCreds(logger::Configuration::STATION, nullptr, &station_password);
        EmitMessage("WiFi AP Password: " + ap_password + "\n", src);
        EmitMessage("WiFi Station Password: " + station_password + "\n", src);
    } else if (src == CommandSource::WirelessPort) {
         ReportSecureConfiguration(src);
    } else {
        EmitMessage("ERR: command source not recognised - who are you?\n", src);
    }
}

/// Set the mDNS responder name for the WiFi system
///
/// \param params   String containing the remainder of the parameters from the command
/// \param src      Stream by which the command arrived

void SerialCommand::SetMDNSName(String const& params, CommandSource src)
{
    if (params.length() < 2) {
        EmitMessage("ERR: mDNS responder name must be two or more characters.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    logger::LoggerConfig.SetMDNSName(params);
    if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
    }
}

/// Report the mDNS responder name for the WiFi system
///
/// \param src  Stream by which the command arrived

void SerialCommand::GetMDNSName(CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        String mdns_name = logger::LoggerConfig.GetMDNSName();
        EmitMessage("WiFi mDNS responder name: " + mdns_name + "\n", src);
    } else if (src == CommandSource::WirelessPort) {
        ReportSecureConfiguration(src);
    } else {
        EmitMessage("ERR: command source not recognised - who are you?!\n", src);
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
            EmitMessage("ERR: manual wireless startup can only be done on serial line.", src);
            if (src == CommandSource::WirelessPort && m_wifi != nullptr)
                m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::UNAVAILABLE);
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
            EmitMessage("ERR: manual wireless shutdown can only be done on serial line.", src);
            if (src == CommandSource::WirelessPort && m_wifi != nullptr)
                m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::UNAVAILABLE);
            return;
        }
    } else if (command == "accesspoint") {
        m_wifi->SetWirelessMode(WiFiAdapter::WirelessMode::ADAPTER_SOFTAP);
        logger::LoggerState.SetWiFiStatus(logger::RunningState::TimePoint::CURRENT, "AP-Enabled");
    } else if (command == "station") {
        m_wifi->SetWirelessMode(WiFiAdapter::WirelessMode::ADAPTER_STATION);
        logger::LoggerState.SetWiFiStatus(logger::RunningState::TimePoint::CURRENT, "Station-Enabled");    
    } else {
        EmitMessage("ERR: wireless management command not recognised.", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr)
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        return;
    }
    if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
    }
}

/// Send a log file to the client (so long as it isn't on BLE, which is way too slow!).  This sends
/// plain binary 8-bit data to the client, which needs to know how to deal with that.  This
/// generally means it really only works on the WiFi connection.
///
/// \param filenum      Log file number to transfer
/// \param src      Stream by which the command arrived.

void SerialCommand::TransferLogFile(String const& filenum, CommandSource src)
{
    String          filename;
    uint32_t        filesize;
    uint16_t        uploadCount;
    uint32_t        file_number = filenum.toInt();
    logger::Manager::MD5Hash filehash;
    unsigned long   tx_start, tx_end, tx_duration;
   
    m_logManager->EnumerateLogFile(file_number, filename, filesize, filehash, uploadCount);
    if (filesize == 0) {
        // This implies File Not Found (since all log files have at least the serialiser
        // version information in them).
        EmitMessage("ERR: File " + filenum + " does not exist.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::NOTFOUND);
        }
        return;
    }
    if (filehash.Empty()) {
        // This can happen if the automated hash construction (in the logger::Manager::Inventory)
        // is not running for some reason.
        m_logManager->HashFile(file_number, filehash);
    }
    switch (src) {
        case CommandSource::SerialPort:
            m_logManager->TransferLogFile(file_number, filehash, Serial);
            break;
        case CommandSource::WirelessPort:
            Serial.printf("DBG: Transferring \"%s\", total %lu bytes.\n", filename.c_str(), filesize);
            tx_start = millis();
            m_wifi->TransferFile(filename, filesize, filehash);
            tx_end = millis();
            tx_duration = (tx_end - tx_start) / 1000;
            Serial.printf("DBG: Transferred in %lu seconds.\n", tx_duration);
            break;
        default:
            Serial.println("ERR: command source not recognised.");
            break;
    }
}

/// Configure whether to invert the bits on either of the NMEA0183 serial ports, in hardware, prior
/// to reception.   This can be used to compensate for reverse polarity connections on the NMEA0183
/// inputs, which is a common problem in intallation.
///
/// \param params   Parameters string for the command: on | off <port-number>
/// \param src      Channel to report information on (Serial, WiFi, BLE)

void SerialCommand::ConfigureSerialPortInvert(String const& params, CommandSource src)
{
    uint32_t    port;
    bool        invert;
    
    if (m_serialLogger == nullptr) {
        EmitMessage("ERR: NMEA0183 logger disabled, cannot run command.\n", src);
        return;
    }
    if (params.startsWith("on")) {
        invert = true;
        port = params.substring(3).toInt();
    } else if (params.startsWith("off")) {
        invert = false;
        port = params.substring(4).toInt();
    } else {
        EmitMessage("ERR: bad command; Syntax: invert on|off <port>\n", src);
        return;
    }
    m_serialLogger->SetRxInvert(port, invert);
}

/// Set up the baud rate for either of the NMEA0183 serial ports.  By default, this should be
/// 4800 baud, as specified in NMEA0183, but some systems run at different rates, and it's
/// possible that this might need to configured.
///
/// \param params   Parameters for the command: <port-number> <baud-rate>
/// \param src      Channel to report information on (Serial, WiFi, BLE)

void SerialCommand::ConfigureSerialPortSpeed(String const& params, CommandSource src)
{
    uint32_t port;
    String baud_rate_str;
    uint32_t baud_rate;
    logger::Configuration::N1KPort channel;
    
    if (m_serialLogger == nullptr) {
        EmitMessage("WARN: NMEA0183 logger disabled, expect no effect from this command.\n", src);
    }
    port = params.substring(0,1).toInt();
    if (port == 1 || port == 2) {
        if (port == 1)
            channel = logger::Configuration::N1KPort::PORT1;
        else
            channel = logger::Configuration::N1KPort::PORT2;
    } else {
        EmitMessage("ERR: serial channel must be in {1,2}.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    baud_rate_str = params.substring(2);
    baud_rate = static_cast<uint32_t>(baud_rate_str.toInt());
    if (baud_rate < 4800 || baud_rate > 115200) {
        EmitMessage("ERR: baud rate implausible; ignoring command.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    logger::LoggerConfig.SetBaudRate(channel, baud_rate);
    if (src == CommandSource::SerialPort) {
        EmitMessage("INFO: speed set, remember to reboot to have this take effect.\n", src);
    } else if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
    } else {
        EmitMessage("ERR: command source not recognised - who are you?\n", src);
    }
}

/// General interface to set up whether the various data interfaces and optional modules are actually
/// actively being recorded or used, respecitvely, on the logger.  Interfaces include:
///     nmea2000    on | off                NMEA2000 CAN-bus data
///     nmea0183    on | off                NMEA0183 RS-422 data
///     imu         on | off                MPU-6050 motion sensor data
///     gnss        on | off                uBloc F9P GNSS receiver RAWX data
///     power       on | off                Power monitoring and emergency shutdown
///     sdio        on | off                SD/MMC interface for SD card (otherwise SPI)
///     bridge      on <port-number> | off  UDP->RS-422 bridge (port number for the UDP broadcast packet)
///
/// \param params   Parameters for the command: on|off <optional>
/// \param src      Channel to report information on (Serial, WiFi, BLE)

void SerialCommand::ConfigureLoggers(String const& params, CommandSource src)
{
    String  logger;
    bool    state;
    int     position;

    if (params.startsWith("on")) {
        state = true;
        position = 3;
    } else if (params.startsWith("off")) {
        state = false;
        position = 4;
    } else {
        EmitMessage("ERR: loggers can be configured 'on' or 'off' only.\n", src);
        return;
    }
    logger = params.substring(position);

    if (logger.startsWith("nmea2000")) {
        logger::LoggerConfig.Enable(logger::Configuration::NMEA2000, state);
    } else if (logger.startsWith("nmea0183")) {
        logger::LoggerConfig.Enable(logger::Configuration::NMEA0183, state);
    } else if (logger.startsWith("imu")) {
        logger::LoggerConfig.Enable(logger::Configuration::IMU, state);
    } else if (logger.startsWith("gnss")) {
        logger::LoggerConfig.Enable(logger::Configuration::GNSS, state);
    } else if (logger.startsWith("power")) {
        logger::LoggerConfig.Enable(logger::Configuration::POWER, state);
    } else if (logger.startsWith("bridge")) {
        if (state) {
            // If we're configuring on, then there should also be a port number
            String port = logger.substring(7);
            uint16_t port_number = port.toInt();
            if (port_number < 1024) {
                EmitMessage("ERR: UDP bridge port is not valid.\n", src);
                return;
            }
            logger::LoggerConfig.SetBridgePort(port_number);
        }
        logger::LoggerConfig.Enable(logger::Configuration::UDPBRIDGE, state);
    } else {
        EmitMessage("ERR: logger name not recognised.\n", src);
    }
}

/// Set whether the logger echos back characters to the host on the interface so that humans can see
/// what they're typing.
///
/// \param params   Parameters for the command: on | off
/// \param src      Channel on which to report the results (Serial, WiFi, BLE)

void SerialCommand::ConfigureEcho(String const& params, CommandSource src)
{
    if (params.startsWith("on")) {
        EchoOn();
    } else if (params.startsWith("off")) {
        EchoOff();
    } else {
        EmitMessage("ERR: echo can be turned 'on' or 'off' only.\n", src);
    }
}

/// Stealth command to turn on "pass through" mode for the logger, which allows the serial interface host
/// computer to send data through the ESP32's UART0, which then gets sent out the TX1 serial interface as
/// an RS-422 signal.  This can be used either to have the logger act as a transmitter without having to
/// reflash with the hardware simulator firmware, or to act as its own data source by looping back TX1 A/B
/// to one of the RX inputs.  The special mode ends when the user sends the string "passthrough" exactly
/// to the interface.  It's wise to also send "echo off" before and "echo on" afterwards to avoid all of
/// the data the host's sending coming back up the USB line.
///
/// \param params   Parameters for the command: [on] (no parameter => switch back to standard operation)
/// \param src      Channel on which to report the results of the command.

void SerialCommand::ConfigurePassthrough(String const& params, CommandSource src)
{
    if (params == "on") {
        m_passThrough = true;
    } else {
        m_passThrough = false;
    }
    EmitMessage("INFO: passthrough mode set to: " + params + "\n", src);
}

/// Report the current configuration of the logger using JSON formatting.  This can
/// be much more efficient if you want to grab a configuration and transfer to
/// another system.  For output on the serial channel (where there's a human behind
/// the wheel), the JSON if formatted; for output on the WiFi channel (where there's
/// a computer behind the terminal), it's unformatted.
///
/// @param src  Command channel that provided the command (and therefore gets the result)
/// @return N/A

void SerialCommand::ReportConfiguration(CommandSource src)
{
    EmitJSON(logger::LoggerConfig.GetConfiguration(false), src);
}

/// As \a ReportConfiguration(), but including the WiFi credentials (and any other secure information).
/// Only used when responding to commands that set or query those items directly.
///
/// @param src  Command channel that provided the command (and therefore gets the result)
/// @return N/A

void SerialCommand::ReportSecureConfiguration(CommandSource src)
{
    EmitJSON(logger::LoggerConfig.GetConfiguration(true), src);
}

/// This pulls from a JSON-format specification all of the parameters required to
/// configure the logger.  This is generally used to do initial configuration through
/// the web server interface.
///
/// \param spec String containing the JSON-format specification to work from
/// \param src  Command interface that provided the specification
/// \return N/A

void SerialCommand::SetupLogger(String const& spec, CommandSource src)
{
    if (logger::LoggerConfig.SetConfiguration(spec)) {
        if (src == CommandSource::WirelessPort)
            ReportConfiguration(src);
        else
            EmitMessage("INFO: Accepted configuration from JSON input string.\n", src);
    } else {
        EmitMessage("ERR: Error accepting configuration from JSON input string.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr)
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
    }
}

/// Report the current state of heap usage in the system.  This reports the maximmum size of the heap,
/// the current free memory in the heap, the low-water mark (lowest free memory since boot), and the
/// largest available chunk of memory on the heap (allowing for monitoring of fragmentation).
///
/// \param src  Channel on which to report summary (Serial, WiFi, BLE).

void SerialCommand::ReportHeapSize(CommandSource src)
{
    logger::HeapMonitor heap;
    String msg = String("Current Heap: ") + heap.HeapSize() + " B total, free: " + heap.CurrentSize() + " B, low-water: "
                    + heap.LowWater() + " B, biggest chunk: " + heap.LargestBlock() + " B.\n";
    EmitMessage(msg, src);
}

/// Report the algorithms being recommended for use on the data, as stored in the logger.  This is
/// broken out because the system has to be able to report the algorithms either on demand, or as a
/// response to setting a new algorithm (or clearing the list), before finalising the file on the
/// NVM store.  (Otherwise, you get a race condition due to the RAII sematics for the store.)
///
/// @param store    Algorithm store object to report.
/// @param src      Channel on which to report the information (typically the same one that sent the command)
/// @return N/A

void SerialCommand::DisplayAlgorithmStore(logger::AlgoRequestStore& store, CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        String algorithms(store.JSONRepresentation(true));
        EmitMessage(algorithms + '\n', src);
    } else if (src == CommandSource::WirelessPort) {
        m_wifi->SetMessage(store.GetContents());
    } else {
        EmitMessage("ERR: request for unknown CommandSource - who are you?\n", src);
    }
}

/// Report the list of algorithms that the logger would request that the post-processing applies to the data
/// from this system (e.g., de-duplication of depth, reputation computation, etc.).  There is no obligation
/// for the post-processing to do this, but knowing which to do, and in which order, is useful.  The algorithms
/// are specified directly by the user, and the logger does no checking: it just replicates what the user
/// requires.
///
/// \param src  Channel on which to report command results (Serial, WiFi, BLE)

void SerialCommand::ReportAlgRequests(CommandSource src)
{
    logger::AlgoRequestStore algstore;
    DisplayAlgorithmStore(algstore, src);
}

/// Set up the list of requests for algorithms to be run on the data at the post-processing stage.
/// Algorithms are specified by a simple string name, and a string of parameters, which can be in
/// any form that the algorithm can parse.
///
/// \param params   Parameters for the algorithm: <alg-name> <alg-params>
/// \param src      Channel on which to report results of command (Serial, WiFi, BLE)

void SerialCommand::ConfigureAlgRequest(String const& params, CommandSource src)
{
    logger::AlgoRequestStore algstore;

    if (params.startsWith("none")) {
        algstore.ClearAlgorithmList();
    } else {
        int split = params.indexOf(' ');
        String alg_name, alg_params;
        if (split < 0) {
            // No space in the string, so there's no parameters for the algorithm
            alg_name = params;
            alg_params = String("None");
        } else {
            alg_name = params.substring(0, split);
            alg_params = params.substring(split+1);
        }
        algstore.AddAlgorithm(alg_name, alg_params);
    }

    DisplayAlgorithmStore(algstore, src);
}

/// Set the string for additional metadata to be applied to the data when it's converted to GeoJSON
/// in post-processing.  The post-processing code can generate a default "platform" element, but if the user
/// sets up a string here, it can be used to completely replaces this (and provide a lot more information)
/// if required.  The code here does not check that the metadata is valid JSON, and just replicates it into
/// the output data files so that the post-processing code has the option to use it if appropriate.  Note
/// that the JSON should be collapsed into a single line so that there are no \r\n in the data (otherwise
/// it'll get split into multiple WIBL commands, and will not be recognised).
///
/// \param params   Parameters for the command: <arbitrary-text>
/// \param src      Channel on which to report results of the command (Serial, WiFi, BLE)

void SerialCommand::StoreMetadataElement(String const& params, CommandSource src)
{
    logger::MetadataStore metastore;
    metastore.SetMetadata(params);
    if (src == CommandSource::SerialPort) {
        EmitMessage("INFO: added metadata element to local configuration.\n", src);
    } else {
        EmitJSON(params, src);
    } 
}

/// Report the user-specified string for auxiliary metadata generation, if set.  This metadata
/// element is optional, but if available, is reported verbatuim, without interpretation.
///
/// \param src  Channel on which to report command results (Serial, WiFi, BLE)

void SerialCommand::ReportMetadataElement(CommandSource src)
{
    logger::MetadataStore metastore;
    String metadata = metastore.JSONRepresentation();
    if (src == CommandSource::SerialPort) {
        EmitMessage("Metadata element: |" + metadata + "|\n", src);
    } else {
        if (metadata.length() == 0) {
            EmitMessage("No metadata element stored in logger.", src);
        } else {
            EmitJSON(metadata, src);
        }
    }
}

void SerialCommand::DisplayNMEAFilter(logger::N0183IDStore const& filter, CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        EmitMessage("NMEA0183 message IDs accepted for logging:\n", src);
        String filter_ids(filter.JSONRepresentation(true));
        EmitMessage(filter_ids + '\n', src);
    } else if (src == CommandSource::WirelessPort) {
        m_wifi->SetMessage(filter.GetContents());
    } else {
         EmitMessage("ERR: request for unknown CommandSource - who are you?\n", src);
    }
}

/// Report the currently configured set of NMEA0183 message IDs that are acceptable for logging.
/// All sentences with a message ID in the list will be written to the log; all others are rejected
/// after reception.
///
/// \param src  Channel on which to report the IDs configured for logging (Serial, WiFi, BLE)

void SerialCommand::ReportNMEAFilter(CommandSource src)
{
    logger::N0183IDStore filter;
    DisplayNMEAFilter(filter, src);
}

/// Add to the list of NMEA0183 sentence message IDs that are allowed to be logged to SD card on
/// reception.  Any sentence with a message ID on the list will be logged; all others will be
/// rejected.  Note that the code does not check the syntax of the message IDs, or that they are
/// exactly three characters, etc. --- that's up to the user.  The string is therefore case
/// sensitive.  The special ID "all" will reset the filter back to the default state where
/// everything is logged.  Note that the code does not consider the talker ID, so INGGA and
/// GPGGA will both be logged if GGA is on the list.
///
/// \param params   Parameters for the command: all | <arbitrary-text>
/// \param src      Channel on which to report the results of the command (Serial, WiFi, BLE)

void SerialCommand::AddNMEAFilter(String const& params, CommandSource src)
{
    logger::N0183IDStore filter;
    if (params == "all") {
        filter.ClearIDList();
    } else {
        filter.AddIDs(params);
    }
    DisplayNMEAFilter(filter, src);
}

/// Display the contents of the PGN list for the NMEA2000 messages that are being sent to the output
/// file as binary data.  The native structure of this is JSON, so we just write it for serial, and
/// send entire for WiFi.
///
/// @param pgns NVM store object for the PGNs
/// @param src  Where to write the output (and therefore how to write the output)

void SerialCommand::DisplayNMEABinaries(logger::N2000PGNStore const& pgns, CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        EmitMessage("NMEA2000 PGN list for binary output:\n", src);
        String pgn_store(pgns.JSONRepresentation(true));
        EmitMessage(pgn_store + '\n', src);
    } else if (src == CommandSource::WirelessPort) {
        m_wifi->SetMessage(pgns.GetContents());
    } else {
        EmitMessage("ERR: request for unknown CommandSource - who are you?\n", src);
    }
}

/// Report the currently configured set of PGNs being written to the output file as binary packets
/// (i.e., as auxiliary data for future use).
///
/// @param src Channel on which to report the IDs configured for logging

void SerialCommand::ReportNMEABinaries(CommandSource src)
{
    logger::N2000PGNStore pgns;
    DisplayNMEABinaries(pgns, src);
}

/// Add (or reset) the list of PGNs being used for reporting to the output file as binary packets
/// (i.e., as auxiliary data for later decoding and debugging).  The command should be a space separated
/// list of decimal PGN numbers, all of which will be recorded in addition to the default set of hard-
/// coded packets, or "clear" which removes all PGNs from the list.
///
/// @param pgns Space-separated list of decimal PGNS, or "clear"
/// @param src  Source to report results of command

void SerialCommand::AddNMEABinary(String const& pgns, CommandSource src)
{
    logger::N2000PGNStore store;
    if (pgns == "clear") {
        store.ClearPGNList();
    } else if (pgns == "all") {
        store.WriteAll(true);
    } else {
        store.AddPGNs(pgns);
    }
    DisplayNMEABinaries(store, src);
}

/// Report the set of scales set for any on-board sensors that record binary data that needs to be
/// scaled to useful units and/or into a float in the first place.  This reports the sensor elements
/// specified in the store as JSON fragments, which should be convertable as usual in any language
/// supporting JSON objects.
///
/// \param src      Channel on which to report the results of the command (Serial, WiFi, BLE)

void SerialCommand::ReportScalesElement(CommandSource src)
{
    logger::ScalesStore scales;
    switch(src) {
        case CommandSource::SerialPort:
            EmitMessage("Sensor scales for on-board sensors:\n", src);
            EmitMessage(scales.JSONRepresentation(true) + '\n', src);
            break;
        case CommandSource::WirelessPort:
            EmitJSON(scales.JSONRepresentation(), src);
            break;
        default:
            EmitMessage("ERR: request for unknown CommandSource - who are you?\n", src);
            if (src == CommandSource::WirelessPort && m_wifi != nullptr)
                m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
            break;
    }
}

/// Report the number of files that are available on the SD card for transfer.
///
/// \param src      Channel on which to report the results of the command (Serial, WiFi, BLE)

void SerialCommand::ReportFileCount(CommandSource src)
{
    uint32_t file_count = m_logManager->CountLogFiles();
    EmitMessage(String(file_count) + "\n", src);
}

void SerialCommand::ReportCatalog(CommandSource src)
{
    EmitJSON(logger::status::GenerateFilelist(m_logManager), src);
}

void SerialCommand::ReportWebserverConfig(CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        bool enable = logger::LoggerConfig.IsEnabled(logger::Configuration::WEBSERVER);
        uint32_t station_delay, station_retries, station_timeout;
        logger::LoggerConfig.GetWiFiJoinParams(&station_retries, &station_delay, &station_timeout);
        EmitMessage(String("Webserver is ") + (enable ? "on" : "off") +
            " with connection delay " + station_delay +
            ", connection timeout " + station_timeout +
            ", and " + station_retries + " retries.\n", src);
    } else if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
    } else {
        EmitMessage("ERR: request for unknown CommandSource - who are you?\n", src);
    }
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
            EmitMessage("ERR: webserver debug can only be set 'on' or 'off.\n", src);
            if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
                m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
            }
        }
        return;
    }
    if (params.startsWith("on")) {
        state = true;
    } else if (params.startsWith("off")) {
        state = false;
    } else {
        EmitMessage("ERR: webserver can be configured 'on' or 'off' on boot only.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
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
        EmitMessage("ERR: webserver parameters must be non-zero.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    if (station_delay > 600 || station_retries > 100 || station_timeout > 60) {
        EmitMessage("ERR: webserver parameters out of range.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }

    logger::LoggerConfig.SetWiFiJoinParams(station_retries, station_delay, station_timeout);
    logger::LoggerConfig.Enable(logger::Configuration::WEBSERVER, state);
    if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
    }
}

/// Report on the current status of the logger, including the WiFi status, the number of files available,
/// and their sizes.  Reporting is done in JSON format, pretty-printed if on the serial stream, as compact
/// as possible if on the WiFi.
///
/// \param src  CommandSource for the stream that generated the request
/// \return N/A

void SerialCommand::ReportCurrentStatus(CommandSource src)
{
    EmitJSON(logger::status::CurrentStatus(m_logManager), src);
}

/// Report the current set of "lab default" configuration parameters set on the logger.  These
/// are the backup parameters that you can reset with the "lab reset" command to give you some
/// sane set of configurations when it all goes wrong.
///
/// \param src  Channel on which this command was received
/// \return N/A

void SerialCommand::ReportLabDefaults(CommandSource src)
{
    logger::Configuration spec("/labdefs.jsn");
    EmitJSON(spec.GetConfiguration(), src);
}

/// Set the JSON-formatted configuration set to use when the user wants to attempt to reset
/// the configuration of the logger to a "known good" state.  Note that the logger does not
/// attempt to validate the JSON data at this stage, so it's entirely possible for the user
/// to mess up the configuration and then have a problem when trying to reset ...
///
/// \param spec JSON-formatted serialised \a String with default configuration
/// \param src  Channel on which this command was received
/// \return N/A

void SerialCommand::SetLabDefaults(String const& spec, CommandSource src)
{
    logger::Configuration defaults("/labdefs.jsn");
    if (defaults.SetConfiguration(spec)) {
        if (src == CommandSource::SerialPort) {
            EmitMessage("INFO: set lab defaults.\n", src);
        } else if (m_wifi != nullptr) {
            if (!EmitJSON(spec, src)) {
                m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
                m_wifi->AddMessage("Invalid input JSON string");
            }
        }
    } else {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: failed to set lab defaults.\n", src);
        } else if (m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
            m_wifi->AddMessage("Failed to set lab defaults.");
        }
    }
    // Configuration (or rather the NVMFile base class) automatically persists the changes
    // on destruction.
}

/// Reset the configuration of the logger to the previous-stored default configuration.  Note
/// that the configuration may be bad (the code here doesn't attempt to validate it when stored),
/// and therefore this configuration may not take.  It's also possible that some of the configurations
/// (such as which loggers are logging) may not take effect until the system is rebooted.
///
/// \param src  Channel on which this command was received
/// \return N/A

void SerialCommand::ResetLabDefaults(CommandSource src)
{
    logger::Configuration defaults("/labdefs.jsn");
    if (defaults.IsValid()) {
        logger::LoggerConfig.SetConfiguration(defaults);
        if (src == CommandSource::SerialPort) {
            EmitMessage("INFO: lab default configuration reset; you may need to reboot for some changes to take effect.\n", src);
        } else if (m_wifi != nullptr) {
            EmitJSON(defaults.GetConfiguration(), src);
        }
    } else {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: no valid lab default configuration set!\n", src);
        } else if (m_wifi != nullptr) {
            m_wifi->AddMessage("No lab defaults stored on logger to reset to.");
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::UNAVAILABLE); // "Service Unavailable"
        }
    }
}

/// Get and report the upload authorisation stored in the logger (if it exists).  This is used to handshake
/// with the upload server if the logger is sending data directly over WiFi to the outside world.
///
/// @param src  CommandSource channel on which the command was received
/// @return N/A

void SerialCommand::GetAuthorisation(CommandSource src)
{
    if (src != CommandSource::SerialPort && src != CommandSource::WirelessPort) {
        EmitMessage("ERR: Request for upload token from unrecognised CommandSource - who are you?\n", src);
        return;
    }
    String token, cert;
    logger::LoggerConfig.GetUploadAuth(&token, &cert);
    if (token.length() == 0 || token == "NOTSET" || cert.length() == 0 || cert == "NOTSET") {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: no upload authorisation stored on logger to report.\n", src);
        } else {
            m_wifi->AddMessage("No upload authorisation stored on logger to report.");
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::UNAVAILABLE);
        }
        return;
    }
    if (src == CommandSource::SerialPort) {
        EmitMessage("Upload token: |" + token + "|\n", src);
        EmitMessage("Upload cert: |" + cert + "|\n", src);
    } else {
        m_wifi->AddMessage(token);
        m_wifi->AddMessage(cert);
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
    if (src != CommandSource::SerialPort && src != CommandSource::WirelessPort) {
        EmitMessage("ERR: Request to set upload token from unrecognised CommandSource - who are you?\n", src);
        return;
    }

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
            EmitMessage("auth command must contain 'token' or 'cert' as first element.", src);
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
    }
    GetAuthorisation(src);
}

/// Generate a downloadable snapshot of the given resource in the log space (i.e., on the SD card) so that
/// it's exposed in the webserver and therefore capable of being downloaded by the browser directly (and
/// therefore automatically downloads to local storage).  The command responds with a JSON description of
/// the URL at which to find the resource that's converted, or empty URL if the conversion was not completed.
///     The known resources might vary by variant of the firmware, but include at least:
///         'catalog'   The list of all known files on the logger, their MD5 hash, size, and names
///         'config'    The current running configuration of the logger
///         'default'   The "lab default" configuration of the logger
///
/// @param resource Target resource from the known list
/// @param src      CommandSource channel on which the command was received
/// @return N/A

void SerialCommand::SnapshotResource(String const& resource, CommandSource src)
{
    String url;
    bool rc;

    if (resource == "config") {
        JsonDocument json(logger::LoggerConfig.GetConfiguration());
        String contents;
        serializeJson(json, contents);
        rc = m_logManager->WriteSnapshot("config.jsn", contents, url);
    } else if (resource == "defaults") {
        logger::Configuration params("/labdefs.jsn");
        String defaults;
        serializeJson(params.GetConfiguration(), defaults);
        rc = m_logManager->WriteSnapshot("defaults.jsn", defaults, url);
    } else if (resource == "catalog") {
        JsonDocument files(logger::status::GenerateFilelist(m_logManager));
        String contents;
        serializeJson(files, contents);
        rc = m_logManager->WriteSnapshot("catalog.jsn", contents, url);
    } else if (resource == "archive") {
        String contents;
        JsonDocument json(logger::LoggerConfig.GetConfiguration());
        serializeJson(json, contents);
        m_logManager->WriteSnapshot("config.jsn", contents, url);
        contents.clear(); // Because the JSON serialisation appends ...
        serializeJson(logger::Configuration("/labdefs.jsn").GetConfiguration(), contents);
        m_logManager->WriteSnapshot("defaults.jsn", contents, url);
        json = JsonDocument(logger::status::GenerateFilelist(m_logManager));
        contents.clear(); // Because the JSON serialisation appends ...
        serializeJson(json, contents);
        m_logManager->WriteSnapshot("catalog.jsn", contents, url);
        url = "/archive";
        rc = true;
    } else {
        EmitMessage("ERR: unknown snapshot resource requested.\n", src);
        return;
    }

    JsonDocument responseJson;
    if (rc)
        responseJson["url"] = url;
    else
        responseJson["url"] = "";
    EmitJSON(std::move(responseJson), src);
}

void SerialCommand::ReportUploadConfig(CommandSource src)
{
    if (src == CommandSource::SerialPort) {
        logger::Configuration::UploadParams params;
        logger::LoggerConfig.GetUploadParams(&params);
        EmitMessage(String("Upload is ") +
            (logger::LoggerConfig.IsEnabled(logger::Configuration::Enables::UPLOADS) ? "on" : "off") +
            " with URL " + params.url() +
            ", connection timeout " + params.timeout + "s" +
            ", upload interval " + params.interval + "s" +
            ", and upload duration " + params.duration + "s\n", src);
    } else if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
    } else {
        EmitMessage("ERR: request from unknown CommandSource - who are you?\n", src);
    }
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
        EmitMessage("ERR: malformed upload specification; see syntax for details.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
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
        EmitMessage("ERR: malformed upload specification; see syntax for details.\n", src);
        if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
        }
        return;
    }
    logger::Configuration::UploadParams upload_params{
        addr, static_cast<uint16_t>(port_value),
        interval_value,
        duration_value,
        timeout_value
    };
    logger::LoggerConfig.SetUploadParams(upload_params);
    if (src == CommandSource::WirelessPort) {
        ReportConfiguration(src);
    }
}

void SerialCommand::ReportCurrentTime(CommandSource src)
{
    uint64_t elapsed_count;
    String timestamp, datetime, source;

    if (m_logManager->Timestamp(elapsed_count, timestamp, datetime, source)) {
        String elapsed_msg = String("Elapsed time count ") + elapsed_count + String(" pseudo-µs\n");
        String timestamp_msg = String("Unix timestamp ") + timestamp + String(" s (") + datetime + String(") UTC\n");
        String source_msg = String("Source: ") + source + String(".\n");
        if (src == CommandSource::SerialPort) {
            EmitMessage(elapsed_msg, src);
            EmitMessage(timestamp_msg, src);
            EmitMessage(source_msg, src);
        } else if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
            m_wifi->AddMessage(elapsed_msg);
            m_wifi->AddMessage(timestamp_msg);
            m_wifi->AddMessage(source_msg);
        }
    } else {
        EmitMessage("WARN: time source cannot yet generate a UTC time reference.\n", src);
    }
}

/// Close the current log file and start the next one in the sequence.  On WiFi, the response is the
/// current status of the logger.
///
/// \param src  Stream by which the command arrived

void SerialCommand::StepLogfile(CommandSource src)
{
    m_logManager->CloseLogfile();
    m_logManager->StartNewLog();
    if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
        ReportCurrentStatus(src);
    }
}

/// Restart the logger hardware.
///
/// \param src  Stream by which the command arrived (unused; the code does not return)

void SerialCommand::Restart(CommandSource src)
{
    ESP.restart();
}

/// Start the Over-the-Air update sequence.  This puts the logger into a loop which ends with a full reset,
/// so the code does not return (and, in particular, the command processor is deleted while running).
///
/// \param src  Stream by which the command arrived

void SerialCommand::StartOTAUpdate(CommandSource src)
{
    EmitMessage("Starting OTA update sequence ...\n", src);
    OTAUpdater updater;
}

/// Stealth command to turn on "pass through" mode (see \a ConfigurePassthrough()).  Note that this is
/// intentionally not listed in the syntax list: it really is just for debugging.
///
/// \param src  Stream by which the command arrived

void SerialCommand::EnablePassthrough(CommandSource src)
{
    ConfigurePassthrough("on", src);
}

/// The command dispatch table.  Each entry gives the command name, the handlers to run with and without
/// parameters, and the text used to generate the help listing, which is therefore always consistent with
/// the commands that are actually available.  The table is constant, so it lives in flash.  Entries
/// are listed in the order that they appear in the help.

const SerialCommand::CommandDef SerialCommand::s_commands[] = {
    {"accept", &SerialCommand::ReportNMEAFilter, &SerialCommand::AddNMEAFilter, 0,
     "accept [NMEA0183-ID | all]",
     "Configure which NMEA0183 messages to accept."},
    {"algorithm", &SerialCommand::ReportAlgRequests, &SerialCommand::ConfigureAlgRequest, 0,
     "algorithm [name params | none]",
     "Add (or report) an algorithm request to the cloud processing."},
    {"auth", &SerialCommand::GetAuthorisation, &SerialCommand::SetAuthorisation, 0,
     "auth [cert|token data]",
     "Set or report the upload authentication information."},
    {"catalog", &SerialCommand::ReportCatalog, nullptr, CMD_HIDDEN,
     "catalog",
     "Report the catalog of log files (JSON)."},
    {"configure", &SerialCommand::ReportConfiguration, &SerialCommand::ConfigureLoggers, 0,
     "configure [on|off logger-name]",
     "Configure individual loggers on/off (or report config)."},
    {"echo", nullptr, &SerialCommand::ConfigureEcho, 0,
     "echo on|off",
     "Control character echo on serial line."},
    {"erase", nullptr, &SerialCommand::EraseLogfile, 0,
     "erase file-number|all",
     "Remove a specific [file-number] or all log files."},
    {"filecount", &SerialCommand::ReportFileCount, nullptr, 0,
     "filecount",
     "Report the number of log files currently available for transfer."},
    {"heap", &SerialCommand::ReportHeapSize, nullptr, 0,
     "heap",
     "Report current free heap size."},
    {"help", &SerialCommand::Syntax, nullptr, 0,
     "help|syntax",
     "Generate this list."},
    {"syntax", &SerialCommand::Syntax, nullptr, CMD_HIDDEN,
     "syntax",
     "Alias for help."},
    {"invert", nullptr, &SerialCommand::ConfigureSerialPortInvert, 0,
     "invert 1|2",
     "Invert polarity of RS-422 input on port 1|2."},
    {"lab defaults", &SerialCommand::ReportLabDefaults, &SerialCommand::SetLabDefaults, 0,
     "lab defaults [specification]",
     "Report, or set, lab default configuration in JSON format."},
    {"lab reset", &SerialCommand::ResetLabDefaults, nullptr, 0,
     "lab reset",
     "Reset configuration to the stored lab defaults, if any."},
    {"led", nullptr, &SerialCommand::ModifyLEDState, 0,
     "led normal|error|initialising|full|data|stopped",
     "[Debug] Set the indicator LED status."},
    {"log", &SerialCommand::ReportConsoleLog, nullptr, 0,
     "log",
     "Output the contents of the console log."},
    {"mdns", &SerialCommand::GetMDNSName, &SerialCommand::SetMDNSName, 0,
     "mdns [name]",
     "Report or set the mDNS responder name for the logger."},
    {"metadata", &SerialCommand::ReportMetadataElement, &SerialCommand::StoreMetadataElement, 0,
     "metadata [platform-specific]",
     "Store or report a platform-specific metadata JSON element."},
    {"ota", &SerialCommand::StartOTAUpdate, nullptr, 0,
     "ota",
     "Start Over-the-Air update sequence for the logger."},
    {"passthrough", &SerialCommand::EnablePassthrough, nullptr, CMD_HIDDEN,
     "passthrough",
     "[Debug] Pass serial input through to NMEA0183 output."},
    {"password", &SerialCommand::GetWiFiPassword, &SerialCommand::SetWiFiPassword, 0,
     "password ap|station [wifi-password]",
     "Set the WiFi password."},
    {"pgn", &SerialCommand::ReportNMEABinaries, &SerialCommand::AddNMEABinary, 0,
     "pgn [NMEA2000 PGN | clear | all]",
     "Configure which additional NMEA2000 messages to record."},
    {"restart", &SerialCommand::Restart, nullptr, 0,
     "restart",
     "Restart the logger module hardware."},
    {"scales", &SerialCommand::ReportScalesElement, nullptr, 0,
     "scales",
     "Report any registered sensor-specific scale factors."},
    {"setup", &SerialCommand::ReportConfiguration, &SerialCommand::SetupLogger, 0,
     "setup [json-specification]",
     "Report the configuration of the logger, or set it, using JSON specifications."},
    {"shipname", &SerialCommand::ReportShipname, &SerialCommand::SetShipname, 0,
     "shipname name",
     "Set the name of the host ship carrying the logger."},
    {"sizes", &SerialCommand::ReportCurrentStatus, nullptr, 0,
     "sizes",
     "Output list of the extant log files, and their sizes in bytes."},
    {"snapshot", nullptr, &SerialCommand::SnapshotResource, 0,
     "snapshot catalog|config|defaults|archive",
     "Prepare a downloadable version of the specified resource in /logs"},
    {"speed", nullptr, &SerialCommand::ConfigureSerialPortSpeed, 0,
     "speed 1|2 baud-rate",
     "Set the baud rate for the RS-422 input channels."},
    {"ssid", &SerialCommand::GetWiFiSSID, &SerialCommand::SetWiFiSSID, 0,
     "ssid ap|station [wifi-ssid]",
     "Set the WiFi SSID."},
    {"status", &SerialCommand::ReportCurrentStatus, nullptr, 0,
     "status",
     "Generate JSON-format status message for current dynamic configuration"},
    {"steplog", &SerialCommand::StepLogfile, nullptr, 0,
     "steplog",
     "Close current log file, and move to the next in sequence."},
    {"stop", &SerialCommand::Shutdown, nullptr, 0,
     "stop",
     "Close files and go into self-loop for power-down."},
    {"time", &SerialCommand::ReportCurrentTime, nullptr, 0,
     "time",
     "Report current real time estimate and source."},
    {"transfer", nullptr, &SerialCommand::TransferLogFile, 0,
     "transfer file-number",
     "Transfer log file [file-number] (WiFi and serial only)."},
    {"uniqueid", &SerialCommand::ReportIdentificationString, &SerialCommand::SetIdentificationString, 0,
     "uniqueid [logger-name]",
     "Set or report the logger's unique identification string."},
    {"upload", &SerialCommand::ReportUploadConfig, &SerialCommand::ConfigureUpload, 0,
     "upload [on|off]|[srvaddr srvport timeout interval duration]",
     "Control whether files are auto-updated when connected"},
    {"verbose", nullptr, &SerialCommand::SetVerboseMode, 0,
     "verbose on|off subsystem",
     "Control verbosity of reporting for the given sub-system."},
    {"version", &SerialCommand::ReportSoftwareVersion, nullptr, 0,
     "version",
     "Report NMEA0183 and NMEA2000 logger version numbers."},
    {"webserver", &SerialCommand::ReportWebserverConfig, &SerialCommand::ConfigureWebserver, 0,
     "webserver on|off delay reties timeout",
     "Configure web-server interface with given retry delay (seconds), retries (int), and connection timeout (seconds)."},
    {"wireless", nullptr, &SerialCommand::ManageWireless, 0,
     "wireless on|off|accesspoint|station",
     "Control WiFi activity [on|off] and mode [accesspoint|station]."},
};

const size_t SerialCommand::s_commandCount = sizeof(s_commands) / sizeof(s_commands[0]);

/// Output a list of known commands, generated from the dispatch table.  Commands marked as hidden
/// are not listed.  If the syntax string is too long to leave room for the description on the same
/// line, then the description is put on a second line.
///
/// \param src  Stream by which the command arrived

void SerialCommand::Syntax(CommandSource src)
{
    const size_t usage_width = 36;      // Columns available for the syntax before the description
    const size_t help_indent = usage_width + 2;

    EmitMessage(String("Command Syntax (V") + SoftwareVersion() + "):\n", src);
    for (size_t i = 0; i < s_commandCount; ++i) {
        CommandDef const& def = s_commands[i];
        if (def.flags & CMD_HIDDEN) continue;
        String line("  ");
        line += def.usage;
        size_t usage_length = strlen(def.usage);
        if (usage_length < usage_width) {
            for (size_t pad = usage_length; pad < usage_width; ++pad) line += ' ';
            line += def.help;
            line += '\n';
        } else {
            line += '\n';
            EmitMessage(line, src);
            line = "";
            for (size_t pad = 0; pad < help_indent; ++pad) line += ' ';
            line += def.help;
            line += '\n';
        }
        EmitMessage(line, src);
    }
}

/// Execute the command strings received from the serial interface(s).  This looks up the first one or two
/// words of the string in the command dispatch table, which has to match the whole name (so "accept"
/// is not "acceptable"), and runs the handler that deals with the command with no parameters if there is nothing
/// further on the line, or the one that deals with parameters if there is.  The parameters are everything
/// after the single space following the command name.  Note that the interface is still fairly fragile,
/// since it doesn't check for differences in case, etc.  The expectation is that commands either come
/// from developers, or through an app, and therefore it shouldn't need to be particularly strong.
///
/// \param cmd  String with the user command to execute.
/// \param src      Stream by which the command arrived

void SerialCommand::Execute(String const& cmd, CommandSource src)
{
    char const *text = cmd.c_str();

    for (size_t i = 0; i < s_commandCount; ++i) {
        CommandDef const& def = s_commands[i];
        size_t name_length = strlen(def.name);
        if (strncmp(text, def.name, name_length) != 0 || (text[name_length] != '\0' && text[name_length] != ' ')) {
            continue;
        }
        if (text[name_length] == '\0') {
            if (def.query != nullptr) {
                (this->*def.query)(src);
            } else {
                EmitMessage(String("ERR: command \"") + def.name + "\" requires parameters; usage: " + def.usage + "\n", src);
                if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
                    m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
                }
            }
        } else {
            if (def.set != nullptr) {
                (this->*def.set)(cmd.substring(name_length + 1), src);
            } else {
                EmitMessage(String("ERR: command \"") + def.name + "\" does not take parameters.\n", src);
                if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
                    m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::BADREQUEST);
                }
            }
        }
        return;
    }
    EmitMessage("ERR: command not recognised: \"" + cmd + "\".\n", src);
    if (src == CommandSource::WirelessPort && m_wifi != nullptr) {
        m_wifi->SetStatusCode(WiFiAdapter::HTTPReturnCodes::NOTFOUND);
    }
}

/// User-level routine to get commands from any number of sources, and attempt to execute
/// them.  The system uses the Serial input by defult, but will also check for commands from the
/// Bluetooth LE UART service if there is a client connected.
///
/// This routine has to be executed regularly to keep the processing rate going, since commands
/// will be ignored if this code does not run.  Running this periodically in the loop() is appropriate.

void SerialCommand::ProcessCommand(void)
{
    if (Serial.available() > 0) {
        int c = Serial.read();
        if (m_echoOn) Serial.printf("%c", c);
        if (c == '\b') {
            // Delete (or at least backspace) character
            m_serialBuffer.RemoveLastCharacter();
        } else {
            m_serialBuffer.AddCharacter(c);
        }
        if (c == '\n') {
            String cmd(m_serialBuffer.Contents());
            m_serialBuffer.Reset();
            if (m_passThrough) {
                if (cmd.startsWith("passthrough")) {
                    ConfigurePassthrough("off", CommandSource::SerialPort);
                } else {
                    Serial1.print(cmd);
                }
            } else {
                cmd.trim();
                
                Serial.printf("Found console command: \"%s\"\n", cmd.c_str());

                Execute(cmd, CommandSource::SerialPort);
            }
        }
    }
    if (m_wifi != nullptr) {
        m_wifi->RunLoop();
        String cmd = m_wifi->ReceivedString();
        if (cmd.length() != 0) {
            cmd.trim();
            Serial.printf("Found WiFi command: \"%s\"\n", cmd.c_str());
            Execute(cmd, CommandSource::WirelessPort);
            m_wifi->TransmitMessages();
        }
        if (m_uploadManager != nullptr) {
            m_uploadManager->UploadCycle();
        }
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

/// Generate a message on the output stream associated with the given source, with
/// the message in JSON format.  This often happens with metadata, configuration,
/// and status information.  The code decodes the JSON, which de facto validates
/// the JSON string.  Deserialisation errors are reported with a single message on
/// the appropriate output stream (on WiFi, this is JSON with a "messages" tag).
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
    EmitJSON(logger::status::GenerateJSON(source), chan);
    return true;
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
        if (m_wifi != nullptr) {
            m_wifi->SetMessage(std::move(json));
        }
    } else {
        Serial.println("ERR: command source not recognised.");
    }
}
