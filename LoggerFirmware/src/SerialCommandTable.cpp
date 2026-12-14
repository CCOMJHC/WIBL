/*! \file SerialCommandTable.cpp
 * \brief Dispatch table, help generation, and command execution for the command processor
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

#include <cstring>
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
    {"auth", &SerialCommand::GetAuthorisation, &SerialCommand::SetAuthorisation, CMD_SECRET,
     "auth [cert|token data]",
     "Set or report the upload authentication information."},
    {"catalog", &SerialCommand::ReportCatalog, nullptr, 0,
     "catalog",
     "Report the log files on the logger, with sizes and hashes, in JSON format."},
    {"configure", &SerialCommand::ReportConfiguration, &SerialCommand::ConfigureLoggers, 0,
     "configure [on|off nmea2000|nmea0183|imu|gnss|power|bridge [port]]",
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
     "invert on|off 1|2",
     "Invert polarity of RS-422 input on port 1|2 (until the next reboot)."},
    {"lab defaults", &SerialCommand::ReportLabDefaults, &SerialCommand::SetLabDefaults, CMD_SECRET,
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
    {"password", &SerialCommand::GetWiFiPassword, &SerialCommand::SetWiFiPassword, CMD_SECRET,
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
    {"setup", &SerialCommand::ReportConfiguration, &SerialCommand::SetupLogger, CMD_SECRET,
     "setup [json-specification]",
     "Report the configuration of the logger, or set it, using JSON specifications."},
    {"shipname", &SerialCommand::ReportShipname, &SerialCommand::SetShipname, 0,
     "shipname name",
     "Set the name of the host ship carrying the logger."},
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
     "upload [on|off | [on] srvaddr srvport timeout interval duration]",
     "Control whether files are auto-uploaded when connected, and where to."},
    {"verbose", nullptr, &SerialCommand::SetVerboseMode, 0,
     "verbose on|off nmea0183|nmea2000|gnss|imu|webserver|timestamper",
     "Control verbosity of reporting for the given sub-system."},
    {"version", &SerialCommand::ReportSoftwareVersion, nullptr, 0,
     "version",
     "Report NMEA0183 and NMEA2000 logger version numbers."},
    {"webserver", &SerialCommand::ReportWebserverConfig, &SerialCommand::ConfigureWebserver, 0,
     "webserver on|off [delay retries timeout]",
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
/// The command is reported on the serial console, except for the parameters of commands that can contain secrets.
///
/// \param cmd  String with the user command to execute.
/// \param src      Stream by which the command arrived

void SerialCommand::Execute(String const& cmd, CommandSource src)
{
    char const *text = cmd.c_str();
    char const *origin = (src == CommandSource::SerialPort) ? "console" : "WiFi";

    for (size_t i = 0; i < s_commandCount; ++i) {
        CommandDef const& def = s_commands[i];
        size_t name_length = strlen(def.name);
        if (strncmp(text, def.name, name_length) != 0 || (text[name_length] != '\0' && text[name_length] != ' ')) {
            continue;
        }
        if (text[name_length] != '\0' && (def.flags & CMD_SECRET)) {
            // Don't copy things like passwords, tokens, and whole configurations to the console
            Serial.printf("Found %s command: \"%s <parameters not shown>\"\n", origin, def.name);
        } else {
            Serial.printf("Found %s command: \"%s\"\n", origin, text);
        }
        if (text[name_length] == '\0') {
            if (def.query != nullptr) {
                (this->*def.query)(src);
            } else {
                Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, String("ERR: command \"") + def.name + "\" requires parameters; usage: " + def.usage + "\n");
            }
        } else {
            if (def.set != nullptr) {
                (this->*def.set)(cmd.substring(name_length + 1), src);
            } else {
                Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, String("ERR: command \"") + def.name + "\" does not take parameters.\n");
            }
        }
        return;
    }
    Serial.printf("Found %s command: \"%s\"\n", origin, text);
    Fail(src, WiFiAdapter::HTTPReturnCodes::NOTFOUND, "ERR: command not recognised: \"" + cmd + "\".\n");
}
