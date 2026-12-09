/*! \file Configuration.h
 *  \brief Provide configuration checks for the module
 *
 * There are a number of parameters that need to be set to configure the logger, including
 * things like which logger functionality to bring up (NMEA0183, NMEA2000, Motion Sensor,
 * Power Monitoring, etc.).  These parameters are managed by the ParamStore module, but need
 * to be checked in a number of different locations.  In order to avoid magic strings appearing
 * everywhere in the code, the Config object centralises these requirements.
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

#ifndef __CONFIGURATION_H__
#define __CONFIGURATION_H__

#include <Arduino.h>
#include "ArduinoJson.h"
#include "NVMFile.h"

namespace logger {

// Firmware software version (i.e., overall firmware, rather than components like Command Processor, etc.)
const int firmware_major = 1;
const int firmware_minor = 8;
const int firmware_patch = 0;

/// @brief Stringify the version information for the firmware itself
String FirmwareVersion(void);

/// @class Configuration
/// @brief Encapsulate the configuration for the logger firmware, including network, serial, and upload settings
///
/// The logger needs to store a number of parameters related to the operation (e.g., which data sources to log,
/// which memory bus to use, the WiFi SSD, etc.)  In order to standardise and encapsulate this, this class
/// provides a standard interface for all of the parameters, and holds the results in a JSON structure that's
/// serialised into a single file using the \a NVMFile interface.  Because the underlying implementation holds the
/// parameters as a serialised string (for memory efficiency at runtime), you code has to convert to a \a JsonDocument
/// for each configuration update.  It's therefore much more efficient to do the configuration using the bulk upload
/// with \a SetConfiguration().

class Configuration : public NVMFile {
public:
    Configuration(String const& basename = "/config.jsn");
    Configuration(String const& basename, Configuration const& ref);

    bool SetConfiguration(String const& json_config);
    bool SetConfiguration(Configuration const& ref);
    JsonDocument GetConfiguration(bool secure = true);
    void SerialiseConfiguration(Serialiser *ser, uint64_t now, bool secure = true);

    bool IsValid(void);

    // Binary enables for the optional components of the system
    enum Enables {
        NMEA0183 = 0,
        NMEA2000,
        IMU,
        GNSS,
        WEBSERVER,
        UPLOADS,
        POWER,
        UDPBRIDGE
    };
    bool IsEnabled(Enables enable);
    void Enable(Enables enable, bool enabled);

    // Basic identity information (unique identifier, and ship name)
    void SetUniqueIdentity(String const& uniqueid);
    void SetShipname(String const& shipname);
    void GetIdentity(String *uniqueid, String *shipname);

    // Parameters associated with the WiFi service, and station join protocols
    enum WiFi {
        ACCESSPOINT = 0,
        STATION
    };
    void SetWiFiSSID(WiFi mode, String const& ssid);
    void SetWiFiPassword(WiFi mode, String const& password);
    void GetWiFiCreds(WiFi mode, String *ssid, String *password);

    void SetWiFiMode(WiFi mode);
    WiFi GetWiFiMode(void);

    void SetWiFiJoinParams(uint32_t retries, uint32_t delay, uint32_t timeout);
    void GetWiFiJoinParams(uint32_t *retries, uint32_t *delay, uint32_t *timeout);

    void SetMDNSName(String const& name);
    String GetMDNSName(void);

    // Setup for the NMEA0183 ports (RS-422 serial UARTs)
    enum N1KPort {
        PORT1 = 0,
        PORT2
    };
    void SetBaudRate(N1KPort port, uint32_t rate);
    uint32_t GetBaudRate(N1KPort port);

    // UDP bridge port (experimental broadcast from UDP packets to NMEA0183)
    void SetBridgePort(uint16_t port);
    uint16_t GetBridgePort(void);

    // Upload server configuration
    struct UploadParams {
        String address;
        uint16_t port;
        float interval;
        float duration;
        float timeout;
        String url(void) const {
            return String("https://") + address + ":" + String(port) + "/";
        }
    };
    void SetUploadParams(UploadParams const& params);
    void GetUploadParams(UploadParams *params);
    void SetUploadAuth(String const *token, String const *cert);
    void GetUploadAuth(String *token, String *cert);

private:
    // We override the private helper functions for the NVMFile base class to make sure that
    // you can't pull out the JSON representation without going through the public interface
    // here, which checks for whether the security secrets should be included in the output.
    String json_representation(bool indented) const;
    JsonDocument get_contents(void) const;
};

class RunningState {
public:
    RunningState(void);

    enum TimePoint {
        AT_BOOT = 0,
        CURRENT
    };
    void SetWiFiStatus(TimePoint when, String const& state);
    String GetWiFiStatus(TimePoint when);

    void SetWiFiAddress(String const& address);
    String GetWiFiAddress(void);

private:
    String m_wifiAddress;
    String m_wifiStatusAtBoot;
    String m_wifiStatusCurrent;
};

extern Configuration LoggerConfig;
extern RunningState LoggerState;

}

#endif
