/*! \file SerialCommandConfig.cpp
 * \brief Command handlers for logger configuration, identity, and snapshots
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
#include "CommandParsing.h"

/// Report the identification string that the user set for the logger.  This is expected to be
/// a unique ID that can be used to identify the logger, but the firmware does not enforce any
/// particular structure for the string.  The output goes to the interface on which the command
/// arrived.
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
    ConfirmChange(src, "INFO: UUID accepted.\n");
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
    ConfirmChange(src, "INFO: Shipname accepted.\n");
}

/// Configure whether to invert the bits on either of the NMEA0183 serial ports, in hardware, prior
/// to reception.   This can be used to compensate for reverse polarity connections on the NMEA0183
/// inputs, which is a common problem in intallation.
///
/// The setting is not saved, so it reverts when the logger is rebooted.
///
/// \param params   Parameters string for the command: on | off <port-number>, where the port is 1 or 2
/// \param src      Channel to report information on (Serial, WiFi)

void SerialCommand::ConfigureSerialPortInvert(String const& params, CommandSource src)
{
    uint32_t    port;
    bool        invert;
    String      port_str;
    
    if (m_serialLogger == nullptr) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "ERR: NMEA0183 logger disabled, cannot run command.\n");
        return;
    }
    if (!cmdparse::ParseOnOff(cmdparse::FirstWord(params, port_str), invert)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: bad command; Syntax: invert on|off <port>\n");
        return;
    }
    if (!cmdparse::ParseUInt(port_str, port, 1, 2)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: serial port must be 1 or 2.\n");
        return;
    }
    m_serialLogger->SetRxInvert(port, invert);
    ConfirmChange(src, "INFO: receive polarity changed (this is not saved, and reverts when the logger is rebooted).\n");
}

/// Set up the baud rate for either of the NMEA0183 serial ports.  By default, this should be
/// 4800 baud, as specified in NMEA0183, but some systems run at different rates, and it's
/// possible that this might need to configured.
///
/// \param params   Parameters for the command: <port-number> <baud-rate>
/// \param src      Channel to report information on (Serial, WiFi)

void SerialCommand::ConfigureSerialPortSpeed(String const& params, CommandSource src)
{
    uint32_t port;
    String baud_rate_str;
    uint32_t baud_rate;
    logger::Configuration::N1KPort channel;
    
    if (m_serialLogger == nullptr) {
        EmitMessage("WARN: NMEA0183 logger disabled, expect no effect from this command.\n", src);
    }
    String port_str(cmdparse::FirstWord(params, baud_rate_str));
    if (!cmdparse::ParseUInt(port_str, port, 1, 2)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: serial channel must be in {1,2}.\n");
        return;
    }
    channel = (port == 1) ? logger::Configuration::N1KPort::PORT1 : logger::Configuration::N1KPort::PORT2;
    if (!cmdparse::ParseUInt(baud_rate_str, baud_rate, 4800, 115200)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: baud rate implausible; ignoring command.\n");
        return;
    }
    logger::LoggerConfig.SetBaudRate(channel, baud_rate);
    ConfirmChange(src, "INFO: speed set, remember to reboot to have this take effect.\n");
}

/// General interface to set up whether the various data interfaces and optional modules are actually
/// actively being recorded or used, respecitvely, on the logger.  Interfaces include:
///     nmea2000    on | off                NMEA2000 CAN-bus data
///     nmea0183    on | off                NMEA0183 RS-422 data
///     imu         on | off                MPU-6050 motion sensor data
///     gnss        on | off                uBloc F9P GNSS receiver RAWX data
///     power       on | off                Power monitoring and emergency shutdown
///     bridge      on <port-number> | off  UDP->RS-422 bridge (port number for the UDP broadcast packet)
///
/// \param params   Parameters for the command: on|off <optional>
/// \param src      Channel to report information on (Serial, WiFi)

void SerialCommand::ConfigureLoggers(String const& params, CommandSource src)
{
    static const struct {
        char const                      *name;
        logger::Configuration::Enables  item;
    } loggers[] = {
        { "nmea2000", logger::Configuration::NMEA2000 },
        { "nmea0183", logger::Configuration::NMEA0183 },
        { "imu",      logger::Configuration::IMU },
        { "gnss",     logger::Configuration::GNSS },
        { "power",    logger::Configuration::POWER },
    };
    bool    state;
    String  rest, extra;

    if (!cmdparse::ParseOnOff(cmdparse::FirstWord(params, rest), state)) {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: loggers can be configured 'on' or 'off' only.\n");
        return;
    }
    String name(cmdparse::FirstWord(rest, extra));

    for (auto const& entry : loggers) {
        if (name == entry.name) {
            if (extra.length() > 0) {
                Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: unexpected parameters after logger name.\n");
                return;
            }
            logger::LoggerConfig.Enable(entry.item, state);
            ConfirmChange(src, "INFO: logger configuration changed; remember to reboot to have this take effect.\n");
            return;
        }
    }
    if (name == "bridge") {
        if (state) {
            // If we're configuring on, then there should also be a port number
            uint32_t port_number;
            if (!cmdparse::ParseUInt(extra, port_number, 1024, 65535)) {
                Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: UDP bridge port is not valid.\n");
                return;
            }
            logger::LoggerConfig.SetBridgePort(static_cast<uint16_t>(port_number));
        } else if (extra.length() > 0) {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: unexpected parameters after logger name.\n");
            return;
        }
        logger::LoggerConfig.Enable(logger::Configuration::UDPBRIDGE, state);
        ConfirmChange(src, "INFO: logger configuration changed; remember to reboot to have this take effect.\n");
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: logger name not recognised.\n");
    }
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
        ConfirmChange(src, "INFO: Accepted configuration from JSON input string.\n");
    } else {
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: Error accepting configuration from JSON input string.\n");
    }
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
        } else if (!EmitJSON(spec, src)) {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "Invalid input JSON string");
        }
    } else {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: failed to set lab defaults.\n", src);
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "Failed to set lab defaults.");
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
        } else {
            EmitJSON(defaults.GetConfiguration(), src);
        }
    } else {
        if (src == CommandSource::SerialPort) {
            EmitMessage("ERR: no valid lab default configuration set!\n", src);
        } else {
            Fail(src, WiFiAdapter::HTTPReturnCodes::UNAVAILABLE, "No lab defaults stored on logger to reset to.");
        }
    }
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
        Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: unknown snapshot resource requested.\n");
        return;
    }

    JsonDocument responseJson;
    if (rc)
        responseJson["url"] = url;
    else
        responseJson["url"] = "";
    EmitJSON(std::move(responseJson), src);
}
