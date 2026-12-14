/*! \file SerialCommandStores.cpp
 * \brief Command handlers for NMEA filters, PGN lists, algorithm requests, metadata, and scales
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

/// Report the contents of one of the NVM stores of lists (NMEA0183 message IDs, NMEA2000 PGNs for binary
/// output, or algorithm requests).  The native structure of these is JSON, so we just write it (with a title
/// line, if there is one) for serial, and send the entire document for WiFi.  This is broken out because
/// the system has to be able to report the list either on demand, or as a response to changing it, before
/// finalising the file on the NVM store.  (Otherwise, you get a race condition due to the RAII sematics for
/// the store.)
///
/// @param store    Store object to report.
/// @param title    Line to output before the list on the serial interface, or nullptr for none
/// @param src      Channel on which to report the information (typically the same one that sent the command)
/// @return N/A

template <class Store>
void SerialCommand::DisplayStore(Store const& store, char const *title, CommandSource src)
{
    if (src == CommandSource::WirelessPort) {
        m_wifi->SetMessage(store.GetContents());
        return;
    }
    if (title != nullptr) EmitMessage(title, src);
    EmitMessage(store.JSONRepresentation(true) + '\n', src);
}

/// Report the list of algorithms that the logger would request that the post-processing applies to the data
/// from this system (e.g., de-duplication of depth, reputation computation, etc.).  There is no obligation
/// for the post-processing to do this, but knowing which to do, and in which order, is useful.  The algorithms
/// are specified directly by the user, and the logger does no checking: it just replicates what the user
/// requires.
///
/// \param src  Channel on which to report command results (Serial, WiFi)

void SerialCommand::ReportAlgRequests(CommandSource src)
{
    logger::AlgoRequestStore algstore;
    DisplayStore(algstore, nullptr, src);
}

/// Set up the list of requests for algorithms to be run on the data at the post-processing stage.
/// Algorithms are specified by a simple string name, and a string of parameters, which can be in
/// any form that the algorithm can parse.
///
/// \param params   Parameters for the algorithm: <alg-name> <alg-params>
/// \param src      Channel on which to report results of command (Serial, WiFi)

void SerialCommand::ConfigureAlgRequest(String const& params, CommandSource src)
{
    logger::AlgoRequestStore algstore;
    String alg_params;
    String alg_name(cmdparse::FirstWord(params, alg_params));

    if (alg_name == "none") {
        if (alg_params.length() > 0) {
            Fail(src, WiFiAdapter::HTTPReturnCodes::BADREQUEST, "ERR: algorithm none takes no parameters.\n");
            return;
        }
        algstore.ClearAlgorithmList();
    } else {
        if (alg_params.length() == 0) {
            // No space in the string, so there's no parameters for the algorithm
            alg_params = String("None");
        }
        algstore.AddAlgorithm(alg_name, alg_params);
    }

    DisplayStore(algstore, nullptr, src);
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
/// \param src      Channel on which to report results of the command (Serial, WiFi)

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
/// \param src  Channel on which to report command results (Serial, WiFi)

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

/// Report the currently configured set of NMEA0183 message IDs that are acceptable for logging.
/// All sentences with a message ID in the list will be written to the log; all others are rejected
/// after reception.
///
/// \param src  Channel on which to report the IDs configured for logging (Serial, WiFi)

void SerialCommand::ReportNMEAFilter(CommandSource src)
{
    logger::N0183IDStore filter;
    DisplayStore(filter, "NMEA0183 message IDs accepted for logging:\n", src);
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
/// \param src      Channel on which to report the results of the command (Serial, WiFi)

void SerialCommand::AddNMEAFilter(String const& params, CommandSource src)
{
    logger::N0183IDStore filter;
    if (params == "all") {
        filter.ClearIDList();
    } else {
        filter.AddIDs(params);
    }
    DisplayStore(filter, "NMEA0183 message IDs accepted for logging:\n", src);
}

/// Report the currently configured set of PGNs being written to the output file as binary packets
/// (i.e., as auxiliary data for future use).
///
/// @param src Channel on which to report the IDs configured for logging

void SerialCommand::ReportNMEABinaries(CommandSource src)
{
    logger::N2000PGNStore pgns;
    DisplayStore(pgns, "NMEA2000 PGN list for binary output:\n", src);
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
    DisplayStore(store, "NMEA2000 PGN list for binary output:\n", src);
}

/// Report the set of scales set for any on-board sensors that record binary data that needs to be
/// scaled to useful units and/or into a float in the first place.  This reports the sensor elements
/// specified in the store as JSON fragments, which should be convertable as usual in any language
/// supporting JSON objects.
///
/// \param src      Channel on which to report the results of the command (Serial, WiFi)

void SerialCommand::ReportScalesElement(CommandSource src)
{
    logger::ScalesStore scales;
    if (src == CommandSource::WirelessPort) {
        EmitJSON(scales.JSONRepresentation(), src);
    } else {
        EmitMessage("Sensor scales for on-board sensors:\n", src);
        EmitMessage(scales.JSONRepresentation(true) + '\n', src);
    }
}
