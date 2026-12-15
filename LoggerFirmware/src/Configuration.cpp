/*! \file Configuration.cpp
 *  \brief Provide configuration checks for the module
 *
 * There are a number of parameters that need to be set to configure the logger, including
 * things like which logger functionality to bring up (NMEA0183, NMEA2000, Motion Sensor,
 * Power Monitoring, etc.).  These parameters are managed by the ParamStore module, but need
 * to be checked in a number of different locations.  In order to avoid magic strings appearing
 * everywhere in the code, the Config object centralises these requirements.
 *
 * Copyright (c) 2021, University of New Hampshire, Center for Coastal and Ocean Mapping.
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

#include <Arduino.h>
#include "LittleFS.h"

#include "Configuration.h"
#include "ArduinoJson.h"
#include "N0183Logger.h"
#include "N2kLogger.h"
#include "SerialCommand.h"
#include "IMULogger.h"
#include "GNSSLogger.h"

namespace logger {

/// @brief  RAII class to mount and unmount the LittleFS filesystem for NVM storage
///
/// In order for us to have a configuration that's valid when the setup routine starts, we need to static
/// instantiate the \a Configuration class, but to do that we need to be able to access files in LittleFS
/// in the flash memory.  Instantiating this RAII class ensures that LittleFS is mounted before any
/// configuration objects are created, and unmounted when the program ends (if it ever does).  Note that the
/// C++ standard ensures that globals are constructed in the order they are defined within a translation unit,
/// so this mountFilesystem object can be constructed before any other global objects that depend on LittleFS
/// so long as it appears first in this unit.
class MountFilesystem {
    public:
        MountFilesystem(void) {
            if (!LittleFS.begin(true)) {
                log_e("Failed to mount LittleFS for NVM store.");
            } else {
                log_i("Mounted LittleFS for NVM store.");
            }
        }
        ~MountFilesystem(void) {
            LittleFS.end();
        }
};

MountFilesystem mountFilesystem; // This should be initialise first, and mount LittleFS for the flash system
Configuration LoggerConfig; ///< Static parameter to use for lookups (rather than making them on the heap)
RunningState LoggerState;   ///< Static parameter to use for lookups (rather than making them on the heap)

static const char *stable_config = "{\"version\": {\"commandproc\": \"1.4.3\"}, \"uniqueID\": \"TNODEID\", \"shipname\": \"Anonymous\", \"enable\": {\"nmea0183\": true, \"nmea2000\": true, \"imu\": false, \"gnss\": false, \"webserver\": true, \"upload\": false, \"powermonitor\": false, \"udpbridge\": false}, \"baudrate\": {\"port1\": 4800, \"port2\": 4800}, \"wifi\": {\"mode\": \"AP\", \"station\": {\"delay\": 20, \"retries\": 5, \"timeout\": 5, \"mdns\": \"wibl\"}, \"ssids\": {\"ap\": \"wibl-config\", \"station\": \"wibl-logger\"}, \"passwords\": {\"ap\": \"wibl-config-password\", \"station\": \"wibl-logger-password\"}}, \"upload\": {\"server\": \"192.168.4.2\", \"port\": 8000, \"timeout\": 5.0, \"interval\": 1800.0, \"duration\": 10.0, \"token\": \"NOTSET\", \"cert\": \"NOTSET\"}, \"processing\": [{\"select\": {\"time\": [], \"depth\": [], \"position\": []}}], \"udpbridge\": 12345}";

/// Generate a printable version of the software version for the logger firmware entire.  Note that
/// this is distinct from the version of the Command Processor, any of the loggers, and of the
/// serialiser.  This is mostly just to indicate what assembly of the components was present at the
/// time the firmware was released for "production".
///
/// @return String containing the major.minor.patch for the system

String FirmwareVersion(void)
{
    String r = String(firmware_major) + "." + String(firmware_minor) + "." + String(firmware_patch);
    return r;
}

Configuration::Configuration(String const& basename)
: NVMFile(basename)
{
    if (!Valid()) {
        // We need to configure the whole setup from the default baseline (i.e., on first boot)
        // Note that we always assume that the configuration is valid, since it's compiled in,
        // and don't check for version, etc.
        Set(String(stable_config));
        Flush();
    }
}

Configuration::Configuration(String const& basename, Configuration const& ref)
: NVMFile(basename)
{
    Set(ref.JSONRepresentation());
    Flush();
}

bool Configuration::SetConfiguration(String const& json_config)
{
    JsonDocument params;
    DeserializationError error = deserializeJson(params, json_config);
    if (error) {
        Serial.printf("ERROR: Failed to parse JSON configuration: %s\n", error.c_str());
        return false;
    }
    // Validate the JSON document before allow it to be applied
    if (!params["version"].is<JsonObject>() ||
        !params["version"]["commandproc"].is<String>()) {
        Serial.printf("ERR: configuration string doesn't have version object, or commandproc; not valid.\n");
        return false;
    }
    if (params["version"]["commandproc"].as<String>() != SerialCommand::SoftwareVersion()) {
        Serial.printf("ERR: configuration version mismatch: expected %s, got %s; not valid.\n",
            SerialCommand::SoftwareVersion().c_str(),
            params["version"]["commandproc"].as<String>().c_str());
        return false;
    }
    Set(params);
    Flush();
    return true;
}

bool Configuration::SetConfiguration(Configuration const& ref)
{
    bool r = Set(ref.Get());
    Flush();
    return r;
}

JsonDocument Configuration::GetConfiguration(bool secure)
{
    JsonDocument params(BeginTransaction());

    // The version information is not guaranteed to be in the configuration, since only the
    // commandproc value is required to set.  This ensures that the current versions are added
    // to the outgoing configuration for reporting.
    params["version"]["firmware"] = FirmwareVersion();
    params["version"]["commandproc"] = SerialCommand::SoftwareVersion();
    params["version"]["nmea0183"] = nmea::N0183::Logger::SoftwareVersion();
    params["version"]["nmea2000"] = nmea::N2000::Logger::SoftwareVersion();
    params["version"]["imu"] = imu::Logger::SoftwareVersion();
    params["version"]["gnss"] = gnss::Logger::SoftwareVersion();
    params["version"]["serialiser"] = Serialiser::SoftwareVersion();

    if (secure) {
        params["shipname"] = "REMOVED";
        params["wifi"]["passwords"]["station"] = "REMOVED";
        params["wifi"]["passwords"]["ap"] = "REMOVED";
        params["upload"]["token"] = "REMOVED";
        params["upload"]["cert"] = "REMOVED";
    }

    return params;
}

void Configuration::SerialiseConfiguration(Serialiser *ser, uint64_t now, bool secure)
{
    JsonDocument config(GetConfiguration(secure));
    String assembled;
    serializeJson(config, assembled);
    Serialisable pkt(sizeof(uint64_t) + sizeof(uint32_t) + assembled.length());
    pkt += now;
    pkt += (uint32_t)assembled.length();
    pkt += assembled.c_str();
    ser->Process(logger::Manager::PacketIDs::Pkt_Setup, pkt);
}

bool Configuration::IsValid(void)
{
    JsonDocument config(GetConfiguration());
    if (config["uniqueID"].as<String>().isEmpty()) {
        return false;
    } else {
        return true;
    }
}

bool Configuration::IsEnabled(Enables enable)
{
    JsonDocument config(GetConfiguration());
    switch(enable) {
        case Enables::NMEA0183:
            return config["enable"]["nmea0183"].as<bool>();
        case Enables::NMEA2000:
            return config["enable"]["nmea2000"].as<bool>();
        case Enables::IMU:
            return config["enable"]["imu"].as<bool>();
        case Enables::GNSS:
            return config["enable"]["gnss"].as<bool>();
        case Enables::WEBSERVER:
            return config["enable"]["webserver"].as<bool>();
        case Enables::UPLOADS:
            return config["enable"]["upload"].as<bool>();
        case Enables::POWER:
            return config["enable"]["powermonitor"].as<bool>();
        case Enables::UDPBRIDGE:
            return config["enable"]["udpbridge"].as<bool>();
        default:
            return false;
    }
}

void Configuration::Enable(Enables enable, bool enabled)
{
    JsonDocument config(BeginTransaction());
    switch(enable) {
        case Enables::NMEA0183:
            config["enable"]["nmea0183"] = enabled;
            break;
        case Enables::NMEA2000:
            config["enable"]["nmea2000"] = enabled;
            break;
        case Enables::IMU:
            config["enable"]["imu"] = enabled;
            break;
        case Enables::GNSS:
            config["enable"]["gnss"] = enabled;
            break;
        case Enables::WEBSERVER:
            config["enable"]["webserver"] = enabled;
            break;
        case Enables::UPLOADS:
            config["enable"]["upload"] = enabled;
            break;
        case Enables::POWER:
            config["enable"]["powermonitor"] = enabled;
            break;
        case Enables::UDPBRIDGE:
            config["enable"]["udpbridge"] = enabled;
            break;
        default:
            Serial.printf("ERR: Configuration::Enable: Unknown enable option %d; ignoring.\n",
                static_cast<int>(enable));
            return;
    }
    EndTransaction(config);
    Flush();
}

void Configuration::SetUniqueIdentity(String const& uniqueid)
{
    JsonDocument config(BeginTransaction());
    config["uniqueID"] = uniqueid;
    EndTransaction(config);
    Flush();
}

void Configuration::SetShipname(String const& shipname)
{
    JsonDocument config(BeginTransaction());
    config["shipname"] = shipname;
    EndTransaction(config);
    Flush();
}

void Configuration::GetIdentity(String *uniqueid, String *shipname)
{
    JsonDocument config(GetConfiguration(true));
    if (uniqueid != nullptr) {
        *uniqueid = config["uniqueID"].as<String>();
    }
    if (shipname != nullptr) {
        *shipname = config["shipname"].as<String>();
    }
}

void Configuration::SetWiFiSSID(WiFi mode, String const& ssid)
{
    JsonDocument config(BeginTransaction());
    config["wifi"]["ssids"][mode == WiFi::STATION ? "station" : "ap"] = ssid;
    EndTransaction(config);
    Flush();
}

void Configuration::SetWiFiPassword(WiFi mode, String const& password)
{
    JsonDocument config(BeginTransaction());
    config["wifi"]["passwords"][mode == WiFi::STATION ? "station" : "ap"] = password;
    EndTransaction(config);
    Flush();
}

void Configuration::GetWiFiCreds(WiFi mode, String *ssid, String *password)
{
    JsonDocument config(GetConfiguration(false));
    if (ssid != nullptr) {
        *ssid = config["wifi"]["ssids"][mode == WiFi::STATION ? "station" : "ap"].as<String>();
    }
    if (password != nullptr) {
        *password = config["wifi"]["passwords"][mode == WiFi::STATION ? "station" : "ap"].as<String>();
    }
}

void Configuration::SetWiFiMode(WiFi mode)
{
    JsonDocument config(BeginTransaction());
    config["wifi"]["mode"] = (mode == WiFi::STATION) ? "Station" : "AP";
    EndTransaction(config);
    Flush();
}

Configuration::WiFi Configuration::GetWiFiMode(void)
{
    JsonDocument config(BeginTransaction());
    String mode = config["wifi"]["mode"].as<String>();
    if (mode == "Station") {
        return WiFi::STATION;
    } else {
        return WiFi::ACCESSPOINT;
    }
}

void Configuration::SetWiFiJoinParams(uint32_t retries, uint32_t delay, uint32_t timeout)
{
    JsonDocument config(BeginTransaction());
    config["wifi"]["station"]["retries"] = retries;
    config["wifi"]["station"]["delay"] = delay;
    config["wifi"]["station"]["timeout"] = timeout;
    EndTransaction(config);
    Flush();
}

void Configuration::GetWiFiJoinParams(uint32_t *retries, uint32_t *delay, uint32_t *timeout)
{
    JsonDocument config(BeginTransaction());
    if (retries != nullptr) {
        *retries = config["wifi"]["station"]["retries"].as<uint32_t>();
    }
    if (delay != nullptr) {
        *delay = config["wifi"]["station"]["delay"].as<uint32_t>();
    }
    if (timeout != nullptr) {
        *timeout = config["wifi"]["station"]["timeout"].as<uint32_t>();
    }
}

void Configuration::SetMDNSName(String const& name)
{
    JsonDocument config(BeginTransaction());
    config["wifi"]["station"]["mdns"] = name;
    EndTransaction(config);
    EndTransaction(config);
    Flush();
}

String Configuration::GetMDNSName(void)
{
    JsonDocument config(BeginTransaction());
    String name = config["wifi"]["station"]["mdns"].as<String>();
    return name;
}

void Configuration::SetBaudRate(N1KPort port, uint32_t rate)
{
    JsonDocument config(BeginTransaction());
    config["baudrate"][port == N1KPort::PORT1 ? "port1" : "port2"] = rate;
    EndTransaction(config);
    Flush();
}

uint32_t Configuration::GetBaudRate(N1KPort port)
{
    JsonDocument config(BeginTransaction());
    return config["baudrate"][port == N1KPort::PORT1 ? "port1" : "port2"].as<uint32_t>();
}

void Configuration::SetBridgePort(uint16_t port)
{
    JsonDocument config(BeginTransaction());
    config["udpbridge"] = port;
    EndTransaction(config);
    Flush();
}

uint16_t Configuration::GetBridgePort(void)
{
    JsonDocument config(BeginTransaction());
    return config["udpbridge"].as<uint16_t>();
}

void Configuration::SetUploadParams(UploadParams const& params)
{
    JsonDocument config(BeginTransaction());
    config["upload"]["server"] = params.address;
    config["upload"]["port"] = params.port;
    config["upload"]["interval"] = params.interval;
    config["upload"]["duration"] = params.duration;
    config["upload"]["timeout"] = params.timeout;
    EndTransaction(config);
    Flush();
}

void Configuration::GetUploadParams(UploadParams *params)
{
    JsonDocument config(BeginTransaction());
    if (params != nullptr) {
        params->address = config["upload"]["server"].as<String>();
        params->port = config["upload"]["port"].as<uint16_t>();
        params->interval = config["upload"]["interval"].as<float>();
        params->duration = config["upload"]["duration"].as<float>();
        params->timeout = config["upload"]["timeout"].as<float>();
    }
}

void Configuration::SetUploadAuth(String const *token, String const *cert)
{
    JsonDocument config(BeginTransaction());
    if (token != nullptr) {
        config["upload"]["token"] = *token;
    }
    if (cert != nullptr) {
        config["upload"]["cert"] = *cert;
    }
    EndTransaction(config);
    Flush();
}

void Configuration::GetUploadAuth(String *token, String *cert)
{
    JsonDocument config(BeginTransaction());
    if (token != nullptr) {
        *token = config["upload"]["token"].as<String>();
    }
    if (cert != nullptr) {
        *cert = config["upload"]["cert"].as<String>();
    }
}

String Configuration::json_representation(bool indented) const
{
    Serial.println("ERROR: you must use the public interface of Configuration to make JSON output.");
    return String();   
}

JsonDocument Configuration::get_contents(void) const
{
    Serial.println("ERROR: you must use the public interface of Configuration to get JSON contents.");
    return JsonDocument();
}

RunningState::RunningState()
    : m_wifiAddress("UNKNOWN"), m_wifiStatusAtBoot("UNKNOWN"), m_wifiStatusCurrent("UNKNOWN")
{}

void RunningState::SetWiFiAddress(String const& address)
{
    m_wifiAddress = address;
}

String RunningState::GetWiFiAddress(void)
{
    return m_wifiAddress;
}

void RunningState::SetWiFiStatus(TimePoint when, String const& status)
{
    switch (when) {
        case TimePoint::CURRENT:
            m_wifiStatusCurrent = status;
            break;
        case TimePoint::AT_BOOT:
            m_wifiStatusAtBoot = status;
            break;
    }
}

String RunningState::GetWiFiStatus(TimePoint when)
{
    switch (when) {
        case TimePoint::CURRENT:
            return m_wifiStatusCurrent;
        case TimePoint::AT_BOOT:
            return m_wifiStatusAtBoot;
        default:
            return String("UNKNOWN");
    }
}

}