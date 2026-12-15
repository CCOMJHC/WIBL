/*! \file SerialCommandSystem.cpp
 * \brief Command handlers for logs, status, diagnostics, and logger control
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
#include "OTAUpdater.h"
#include "Configuration.h"
#include "HeapMonitor.h"
#include "NVMFile.h"
#include "IMULogger.h"
#include "DataMetrics.h"
#include "Status.h"
#include "CommandParsing.h"

/// Generate a copy of the console log (/console.log in the root directory of the attached SD card)
/// on the output serial stream.  This can't be sent to the WiFi web server.
///
/// \param src  Stream by which the command arrived

void SerialCommand::ReportConsoleLog(CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::NOTIMPLEMENTED, "ERR: cannot stream console log to WiFi web server.\n");
        return;
    }
    Serial.println("*** Current console log start.");
    m_logManager->DumpConsoleLog(Serial);
    Serial.println("*** Current console log end.");
}

/// Report the version string for the current logger implementation.  The output goes to the
/// interface on which the command arrived.
///
/// \param src  Stream by which the command arrived

void SerialCommand::ReportSoftwareVersion(CommandSource src)
{
    EmitMessage(String("Firmware:          ") + logger::FirmwareVersion() + "\n", src);
    EmitMessage(String("Serialiser:        ") + Serialiser::SoftwareVersion() + "\n", src);
    EmitMessage(String("Command Processor: ") + SoftwareVersion() + "\n", src);
    EmitMessage(String("NMEA2000:          ") + nmea::N2000::Logger::SoftwareVersion() + "\n", src);
    EmitMessage(String("NMEA0183:          ") + nmea::N0183::Logger::SoftwareVersion() + "\n", src);
    EmitMessage(String("GNSS:              ") + gnss::Logger::SoftwareVersion() + "\n", src);
    EmitMessage(String("IMU:               ") + imu::Logger::SoftwareVersion() + "\n", src);
}

/// Erase one, or all, of the log files currently on the SD card.  If the string is "all", all
/// files are removed, including the current one (i.e., the logger stops, removes the file,
/// then re-starts a new one).  Otherwise the string is converted to an integer, and that
/// file is removed if it exists.  Confirmation messages are sent to the interface on which the
/// command arrived.
///
/// \param filenum  String representation of the file number of the log file to remove, or "all"
/// \param src      Stream by which the command arrived

void SerialCommand::EraseLogfile(String const& filenum, CommandSource src)
{
    bool success = true;
    uint32_t file_num = 0;
    if (filenum == "all") {
        m_logManager->RemoveAllLogfiles();
    } else {
        if (!cmdparse::ParseUInt(filenum, file_num, 0, 0xFFFFFFFFUL)) {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: erase requires a log file number, or 'all'.\n");
            return;
        }
        if (!m_logManager->RemoveLogFile(file_num)) {
            success = false;
        }
    }
    if (success) {
        ReportCurrentStatus(src);
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::NOTFOUND, String("Failed to erase log file ") + file_num + "\n");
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
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: LED status command not recognised.\n");
    }
}

/// Set up for verbose reporting of messages received by the logger from the NMEA2000 bus.  This
/// is useful only for debugging, since it generates a lot of traffic on the serial output stream.  Allowable
/// options are "on" and "off".
///
/// \param mode String with "on" or "off" and a subsystem name to configure verbose reporting mode

void SerialCommand::SetVerboseMode(String const& spec, CommandSource src)
{
    String subsys;
    String mode(cmdparse::FirstWord(spec, subsys));
    bool verbosity;
    if (!cmdparse::ParseOnOff(mode, verbosity)) {
        String msg("ERR: verbosity mode |");
        msg += mode + "| not recognised.\n";
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, msg);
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
        m_wifi->SetVerbose(verbosity);
    } else if (subsys == "timestamper") {
        m_logManager->SetTimestamperVerbosity(verbosity);
    } else {
        String msg("ERR: verbose subsystem |");
        msg += subsys + "| not recognised.\n";
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, msg);
        return;
    }
    EmitMessage("INFO: verbose reporting for " + subsys + " set " + (verbosity ? "on" : "off") + ".\n", src);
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

/// Send a log file to the client (only on the serial and WiFi interfaces).  This sends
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
    uint32_t        file_number;
    logger::Manager::MD5Hash filehash;
    unsigned long   tx_start, tx_end, tx_duration;

    if (!cmdparse::ParseUInt(filenum, file_number, 0, 0xFFFFFFFFUL)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: transfer requires a log file number.\n");
        return;
    }
    m_logManager->EnumerateLogFile(file_number, filename, filesize, filehash, uploadCount);
    if (filesize == 0) {
        // This implies File Not Found (since all log files have at least the serialiser
        // version information in them).
        Fail(src, WiFiAdapter::HTTPReturnCodes::NOTFOUND, "ERR: File " + filenum + " does not exist.\n");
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

/// Set whether the logger echos back characters to the host on the interface so that humans can see
/// what they're typing.
///
/// \param params   Parameters for the command: on | off
/// \param src      Channel on which to report the results (Serial, WiFi)

void SerialCommand::ConfigureEcho(String const& params, CommandSource src)
{
    bool state;
    if (!cmdparse::ParseOnOff(params, state)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: echo can be turned 'on' or 'off' only.\n");
    } else if (state) {
        EchoOn();
    } else {
        EchoOff();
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

/// Report the current state of heap usage in the system.  This reports the maximmum size of the heap,
/// the current free memory in the heap, the low-water mark (lowest free memory since boot), and the
/// largest available chunk of memory on the heap (allowing for monitoring of fragmentation).
///
/// \param src  Channel on which to report summary (Serial, WiFi).

void SerialCommand::ReportHeapSize(CommandSource src)
{
    logger::HeapMonitor heap;
    String msg = String("Current Heap: ") + heap.HeapSize() + " B total, free: " + heap.CurrentSize() + " B, low-water: "
                    + heap.LowWater() + " B, biggest chunk: " + heap.LargestBlock() + " B.\n";
    EmitMessage(msg, src);
}

/// Report the number of files that are available on the SD card for transfer.
///
/// \param src      Channel on which to report the results of the command (Serial, WiFi)

void SerialCommand::ReportFileCount(CommandSource src)
{
    uint32_t file_count = m_logManager->CountLogFiles();
    EmitMessage(String(file_count) + "\n", src);
}

void SerialCommand::ReportCatalog(CommandSource src)
{
    EmitJSON(logger::status::GenerateFilelist(m_logManager), src);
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

void SerialCommand::ReportCurrentTime(CommandSource src)
{
    uint64_t elapsed_count;
    String timestamp, datetime, source;

    if (m_logManager->Timestamp(elapsed_count, timestamp, datetime, source)) {
        String elapsed_msg = String("Elapsed time count ") + elapsed_count + String(" pseudo-µs\n");
        String timestamp_msg = String("Unix timestamp ") + timestamp + String(" s (") + datetime + String(") UTC\n");
        String source_msg = String("Source: ") + source + String(".\n");
        EmitMessage(elapsed_msg, src);
        EmitMessage(timestamp_msg, src);
        EmitMessage(source_msg, src);
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "WARN: time source cannot yet generate a UTC time reference.\n");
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
    if (src == CommandSource::WirelessPort) {
        ReportCurrentStatus(src);
    }
}

/// Restart the logger hardware.  As for \a Shutdown(), the current log file and the console file are closed first so
/// that nothing is lost.
///
/// \param src  Stream by which the command arrived (unused; the code does not return)

void SerialCommand::Restart(CommandSource src)
{
    m_logManager->CloseLogfile();
    Serial.println("INFO: Restarting under control.");
    m_logManager->Syslog("INFO: Restarting under control.");
    m_logManager->CloseConsole();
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
