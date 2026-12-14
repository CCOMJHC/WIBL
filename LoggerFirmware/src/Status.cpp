/*!\file Status.cpp
 * \brief General commands to support status report generation
 *
 * The logger needs to generate status information to report to the user, and for
 * uploads when enabled.  The free functions here manage this process, and the
 * construction of JsonDocuments (without the memory hassles).
 *
 * Copyright (c) 2024, University of New Hampshire, Center for Coastal and Ocean Mapping.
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

#include "ArduinoJson.h"
#include "LogManager.h"
#include "Configuration.h"
#include "N0183Logger.h"
#include "N2kLogger.h"
#include "IMULogger.h"
#include "GNSSLogger.h"
#include "SerialCommand.h"
#include "DataMetrics.h"

namespace logger {
namespace status {

/// Generate a list of all known files on the logger (and their attributes) into
/// an existing JSON document.  This includes the number of files, their reference
/// IDs, sizes, MD5 hashes, and filenames in the store.
///
/// @param filelist JsonDocument with the file list, ready to insert

JsonDocument GenerateFilelist(logger::Manager *m)
{
    auto fileNumbers = m->GetLogFileNumbers();

    // Start small. We really don't want this first allocation to fail.
    JsonDocument doc;

    // Assume the list will be truncated, because we might not have enough memory
    // to set it to true later when allocation fails.
    doc["files"]["isTruncated"] = true;
    for (int n = 0; n < fileNumbers.size(); ++n) {
        auto fileNumber = fileNumbers[n];

        String filename;
        uint32_t filesize;
        logger::Manager::MD5Hash filehash;
        uint16_t uploadCount;
        m->EnumerateLogFile(fileNumber, filename, filesize, filehash, uploadCount);
        JsonDocument entry;
        entry["id"] = fileNumber;
        entry["len"] = filesize;
        if (!filehash.Empty())
            entry["md5"] = filehash.Value();
        entry["url"] = filename;
        entry["uploads"] = uploadCount;

        while (!doc["files"]["detail"].add(entry.as<JsonObject>())) {
            // Not enough free capacity to add the entry. Note that the addition
            // can partially work, so you can end up with ain malformed entry at
            // the end of the array.  We therefore remove this last
            // element before continuing -- luckily, it should be at the index in
            // the array of the file number.
            doc["files"]["detail"].remove(n);
            return doc;
        }
    }
    doc["files"]["isTruncated"] = false;
    return doc;
}

JsonDocument CurrentStatus(logger::Manager *m)
{
    JsonDocument lkg(logger::Metrics.LastKnownGood(m->GetElapsedTime()));
    JsonDocument status;

    status["version"]["firmware"] = logger::FirmwareVersion();
    status["version"]["commandproc"] = SerialCommand::SoftwareVersion();
    status["version"]["nmea0183"] = nmea::N0183::Logger::SoftwareVersion();
    status["version"]["nmea2000"] = nmea::N2000::Logger::SoftwareVersion();
    status["version"]["imu"] = imu::Logger::SoftwareVersion();
    status["version"]["gnss"] = gnss::Logger::SoftwareVersion();
    status["version"]["serialiser"] = Serialiser::SoftwareVersion();

    uint64_t elapsed_count;
    String timestamp, datetime, source;
    if (!m->Timestamp(elapsed_count, timestamp, datetime, source)) {
        elapsed_count = 0;
        timestamp = "NOT AVAILABLE";
        datetime = "NOT AVAILABLE";
        source = "NOT AVAILABLE";
    }
    status["elapsed"] = elapsed_count;
    status["timeref"]["timestamp"] = timestamp;
    status["timeref"]["datetime"] = datetime;
    status["timeref"]["source"] = source;

    status["supply"] = logger::Metrics.SupplyVoltage();
    status["cycle"] = logger::Metrics.CycleRate();

    String server_status = logger::LoggerState.GetWiFiStatus(logger::RunningState::CURRENT),
           boot_status = logger::LoggerState.GetWiFiStatus(logger::RunningState::AT_BOOT),
           address = logger::LoggerState.GetWiFiAddress();
    status["webserver"]["current"] = server_status;
    status["webserver"]["boot"] = boot_status;
    status["webserver"]["address"] = address;

    status["data"] = lkg;

    uint64_t totalFileSize = 0;
    auto totalFileCount = m->CountLogFiles(&totalFileSize);
    auto files = status["files"].to<JsonObject>();
    files["totalFileCount"] = totalFileCount;
    files["totalFileSize"] = totalFileSize;

    return status;
}

/// Convert a string to a JSON document.  The document grows as required, so if the conversion runs out of
/// memory, then trying again would not help; this is reported (along with any other failure) by returning a
/// document with an "error" element rather than the contents of the string.
///
/// @param source   String containing the (minified) JSON
/// @param ok       Output (if not null): true if the string was converted, false if the result is an error document
/// @return The JSON document, or an error document

JsonDocument GenerateJSON(String const& source, bool *ok)
{
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, source);
    if (err == DeserializationError::Ok) {
        if (ok != nullptr) *ok = true;
        return doc;
    }
    // Something went wrong on the deserialisation so we need to report that to the end user.  This
    // really shouldn't happen for the internal JSON, which should always be well formed, but ...
    if (ok != nullptr) *ok = false;
    JsonDocument error_doc;
    error_doc["error"]["message"] = String("failed to render string to JSON for transaction");
    error_doc["error"]["detail"] = err.c_str();
    return error_doc;
}

}
}
