/*! \file SerialCommand.h
 *  \brief Interface for command line processing for the application
 *
 *  The logger takes commands on the serial input line from the user application (or
 *  the user if it's connected to a terminal).  This code generates the interface for
 *  executing those commands.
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

#ifndef __SERIAL_COMMAND_H__
#define __SERIAL_COMMAND_H__

#include <Arduino.h>
#include "N2kLogger.h"
#include "N0183Logger.h"
#include "GNSSLogger.h"
#include "IMULogger.h"
#include "PointBridge.h"
#include "LogManager.h"
#include "StatusLED.h"
#include "WiFiAdapter.h"
#include "IncrementalBuffer.h"
#include "NVMFile.h"
#include "AutoUpload.h"

/// \class SerialCommand
/// \brief Implement a simple ASCII command language for the logger
///
/// The \a SerialCommand object encapsulates a simple command language for the logger,
/// which relies on ASCII commands provided over the Arduino "Serial" object, or from a client
/// of the WiFi web server.  Output from the commands is routed back to the interface on which
/// the command arrived: the Arduino "Serial" UART, or a JSON response on the WiFi interface.
///
/// The code stores copies of the pointers for the logger and status LED controllers, but does
/// not manage them.  The WiFi adapter, the NMEA0183 UDP bridge, and the auto-upload manager are
/// managed locally.
///
/// Like most Arduino code, the \a ProcessCommand method needs to be called regularly to
/// check for commands, and execute them.
///
/// Commands are found through a constant table (\a s_commands, in SerialCommandTable.cpp), which
/// gives the handler to run for a command with and without parameters, and the text for the
/// \a help command.  To add a command, write a handler with the signature of a \a QueryHandler
/// (no parameters) and/or \a SetHandler (with parameters), and add a row to the table.  Handlers
/// report errors with \a Fail(), and confirm successful changes with \a ConfirmChange(), so that
/// the response is appropriate for the interface on which the command arrived.  The implementation
/// is spread over several files:
///   - SerialCommand.cpp:            construction, polling for commands, and output routines
///   - SerialCommandTable.cpp:       the command table, help, and command execution
///   - SerialCommandConfig.cpp:      configuration, identity, and snapshot commands
///   - SerialCommandWiFi.cpp:        WiFi, web server, upload, and authorisation commands
///   - SerialCommandStores.cpp:      NMEA filters, PGN lists, algorithm requests, metadata, and scales
///   - SerialCommandSystem.cpp:      log file, status, diagnostic, and logger control commands

class SerialCommand {
public:
    /// \brief Default constructor for the command processor
    SerialCommand(nmea::N2000::Logger *canLogger, nmea::N0183::Logger *serialLogger,
                  gnss::Logger *gnssLogger, imu::Logger *imuLogger,
                  logger::Manager *logManager, StatusLED *led);
    /// \brief Default destructor
    ~SerialCommand();
    
    /// \brief Poll for commands, and execute if they've been received.
    void ProcessCommand(void);

    /// \brief Stop logging immediately for emergency power-down
    void EmergencyStop(void);
    
    /// \enum CommandSource
    /// \brief Identify the source of the command being processed
    
    enum CommandSource {
        SerialPort,     ///< The USB serial connection to a monitoring computer
        WirelessPort    ///< WiFi socket from a client
    };

    /// \brief Turn on character echo on the Serial interface so that the user can see what's being typed
    void EchoOn(void) { m_echoOn = true; }
    /// \brief Turn off character echo on the Serial interface
    void EchoOff(void) { m_echoOn = false; }
    
    /// \brief Provide a string representation of the command processor version
    static String SoftwareVersion(void);

private:
    /// \brief Handler for a command given without parameters (queries and actions)
    typedef void (SerialCommand::*QueryHandler)(CommandSource src);
    /// \brief Handler for a command given with parameters (the text after the command name)
    typedef void (SerialCommand::*SetHandler)(String const& params, CommandSource src);

    /// \brief Flags for entries in the command table
    enum CommandFlags : uint8_t {
        CMD_HIDDEN = 0x01,  ///< Command is valid, but not listed by the help command
        CMD_SECRET = 0x02   ///< Parameters may contain secrets, so are not echoed to the console
    };

    /// \struct CommandDef
    /// \brief One entry in the command dispatch table
    ///
    /// A command is recognised when its name matches the start of the command string, either exactly
    /// or followed by a space.  With no parameters, the \a query handler is run; with parameters, the
    /// \a set handler is run.  A null handler means that form of the command is not allowed.

    struct CommandDef {
        char const      *name;      ///< Command name (one or two words, lower case)
        QueryHandler    query;      ///< Handler when there are no parameters (or nullptr)
        SetHandler      set;        ///< Handler when there are parameters (or nullptr)
        uint8_t         flags;      ///< Combination of CommandFlags
        char const      *usage;     ///< Syntax string for the help listing
        char const      *help;      ///< One-line description for the help listing
    };

    static const CommandDef s_commands[];   ///< Command dispatch table
    static const size_t     s_commandCount; ///< Number of entries in the dispatch table

    nmea::N2000::Logger *m_CANLogger;   ///< Pointer for the logger object to use
    nmea::N0183::Logger *m_serialLogger;///< Pointer for the NMEA0183 message handler
    nmea::N0183::PointBridge *m_bridge; ///< Pointer for the WiFi/UDP -> NEMA0183 bridge
    gnss::Logger        *m_gnssLogger;  ///< Pointer to the GNSS module if available
    imu::Logger         *m_imuLogger;   ///< Pointer to the IMU logger if available
    net::UploadManager  *m_uploadManager; ///< Pointer to the auto-upload manager
    logger::Manager     *m_logManager;  ///< Object to write to SD files and console log
    StatusLED           *m_led;         ///< Pointer for the status LED controller
    WiFiAdapter         *m_wifi;        ///< Pointer for the WiFi interface, once it comes up
    logger::IncBuffer   m_serialBuffer; ///< Space to assemble serial commands that doesn't block runtime
    bool                m_echoOn;       ///< Flag: indicate that characters from serial should be echoed back
    bool                m_passThrough;  ///< Flag: indicate that strings should be passed through to NMEA0183 transmit
    bool                m_serialOverflow;///< Flag: the serial command being assembled is too long for the buffer

    /// \brief Print the console log on the output stream(s)
    void ReportConsoleLog(CommandSource src);
    /// \brief Report the logger software version string
    void ReportSoftwareVersion(CommandSource src);
    /// \brief Erase one or all of the data log files
    void EraseLogfile(String const& filenum, CommandSource src);
    /// \brief Set the state of the LEDs (primarily for testing)
    void ModifyLEDState(String const& command, CommandSource src);
    /// \brief Report the logger's user-specified identification string
    void ReportIdentificationString(CommandSource src);
    /// \brief Set the logger's user-specified identification string
    void SetIdentificationString(String const& identifier, CommandSource src);
    /// \brief Report the host ship's name
    void ReportShipname(CommandSource src);
    /// \brief Set the host ship's name
    void SetShipname(String const& name, CommandSource src);
    /// \brief Turn on/off verbose information on messages received
    void SetVerboseMode(String const& spec, CommandSource src);
    /// \brief Shut down logging for safe power removal
    void Shutdown(CommandSource src);
    /// \brief Restart the logger hardware
    void Restart(CommandSource src);
    /// \brief Close the current log file and start the next one in sequence
    void StepLogfile(CommandSource src);
    /// \brief Start the Over-the-Air update sequence (does not return)
    void StartOTAUpdate(CommandSource src);
    /// \brief Turn on pass-through of serial input to the NMEA0183 transmitter
    void EnablePassthrough(CommandSource src);
    /// \brief Set the WiFi SSID string
    void SetWiFiSSID(String const& params, CommandSource src);
    /// \brief Get the WiFi SSID string
    void GetWiFiSSID(CommandSource src);
    /// \brief Set the WiFi password string
    void SetWiFiPassword(String const& params, CommandSource src);
    /// \brief Get the WiFi password string
    void GetWiFiPassword(CommandSource src);
    /// \brief Set the mDNS responder name for the WiFi system
    void SetMDNSName(String const& params, CommandSource src);
    /// \brief Get the mDNS responder name for the WiFi system
    void GetMDNSName(CommandSource src);
    /// \brief Turn the WiFi interface either on or off
    void ManageWireless(String const& command, CommandSource src);
    /// \brief Send a log file to the client
    void TransferLogFile(String const& command, CommandSource src);
    /// \brief Set up receiver on UARTs for inverting input (to deal with polarity problems)
    void ConfigureSerialPortInvert(String const& command, CommandSource src);
    /// \brief Set up baud rate for the UARTs
    void ConfigureSerialPortSpeed(String const& command, CommandSource src);
    /// \brief Configure whether to bring on individual loggers
    void ConfigureLoggers(String const& command, CommandSource src);
    /// \brief Configure whether to echo characters on Serial back to the host
    void ConfigureEcho(String const& command, CommandSource src);
    /// \brief Configure whether to pass through characters on Serial to NMEA0183
    void ConfigurePassthrough(String const& command, CommandSource src);
    /// \brief Set up algorithm requests for later post-processing
    void ConfigureAlgRequest(String const& command, CommandSource src);
    /// \brief Report configuration parameters (without credentials)
    void ReportConfiguration(CommandSource src);
    /// \brief Report configuration parameters, including credentials
    void ReportSecureConfiguration(CommandSource src);
    /// \brief Set up all configuration parameters from a JSON string
    void SetupLogger(String const& spec, CommandSource src);
    /// \brief Report algorithms that the logger requests be run on the data
    void ReportAlgRequests(CommandSource src);
    /// \brief Report heap size during run-time
    void ReportHeapSize(CommandSource src);
    /// \brief Show a list of known commands
    void Syntax(CommandSource src);
    /// \brief Store a metdata element to be added to each data file
    void StoreMetadataElement(String const& command, CommandSource src);
    /// \brief Dump out the metadata element stored in the flash memory
    void ReportMetadataElement(CommandSource src);
    /// \brief Dump out the list of NMEA0183 messages that are accepted
    void ReportNMEAFilter(CommandSource src);
    /// \brief Add/reset the NMEA0183 messages accepted for logging
    void AddNMEAFilter(String const& command, CommandSource src);
    /// \brief Dump out the list of NMEA2000 PGNs that are being stored as binary data
    void ReportNMEABinaries(CommandSource src);
    /// \brief Add/reset the NMEA2000 PGNs that are being stored as binary data
    void AddNMEABinary(String const& command, CommandSource src);
    /// \brief Dump out the scales element stored in the flash memory
    void ReportScalesElement(CommandSource src);
    /// \brief Report the number of log files available on the SD card
    void ReportFileCount(CommandSource src);
    /// \brief Report the properties of all log files on the SD card
    void ReportCatalog(CommandSource src);
    /// \brief Report the configuration of the web-server
    void ReportWebserverConfig(CommandSource src);
    /// \brief Configure the web-server for system config/management
    void ConfigureWebserver(String const& command, CommandSource src);
    /// \brief Report on the current status of the logger
    void ReportCurrentStatus(CommandSource src);
    /// \brief Report the lab-default configuration JSON string
    void ReportLabDefaults(CommandSource src);
    /// \brief Set the lab-default configuration JSON string
    void SetLabDefaults(String const& spec, CommandSource src);
    /// \brief Reset the configuration to lab-default configuration JSON string
    void ResetLabDefaults(CommandSource src);
    /// @brief Report the upload authorisation information
    void GetAuthorisation(CommandSource src);
    /// @brief Set the upload token used to authenticate transmissions
    void SetAuthorisation(String const& data, CommandSource src);
    /// @brief Generate a downloadable version of a given resource in /log directory
    void SnapshotResource(String const& resource, CommandSource src);
    /// @brief Report the auto-upload configuration status
    void ReportUploadConfig(CommandSource src);
    /// @brief Set the auto-upload configuration status
    void ConfigureUpload(String const& command, CommandSource src);
    /// \brief Query the current time, reference, and source
    void ReportCurrentTime(CommandSource src);
    /// \brief Look up a command in the dispatch table, and execute it if found
    void Execute(String const& command, CommandSource src);
    
    /// \brief Generate a string on the appropriate output stream
    void EmitMessage(String const& msg, CommandSource src);
    /// \brief Generate a constant string on the appropriate output stream (avoiding a copy on Serial)
    void EmitMessage(char const *msg, CommandSource src);
    /// \brief Report an error on the appropriate output stream, and set the WiFi status code if appropriate
    void Fail(CommandSource src, WiFiAdapter::HTTPReturnCodes code, String const& msg);
    /// \brief Report an error (constant string) on the appropriate output stream, and set the WiFi status code
    void Fail(CommandSource src, WiFiAdapter::HTTPReturnCodes code, char const *msg);
    /// \brief Confirm a successful configuration change (message on Serial, configuration JSON on WiFi)
    void ConfirmChange(CommandSource src, char const *serial_msg = nullptr, bool secure = false);
    /// \brief Send stringified JSON, with error reporting
    bool EmitJSON(String const& source, CommandSource src);
    /// \brief Send a JSON document, with error reporting
    void EmitJSON(JsonDocument && json, CommandSource src);
    /// @brief Display one of the NVM list stores (NMEA0183 IDs, NMEA2000 PGNs, algorithm requests)
    template <class Store>
    void DisplayStore(Store const& store, char const *title, CommandSource src);
};

#endif
