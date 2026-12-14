# Release Notes: Logger Firmware

## Firmware 1.8.0 (in development)

### Command processor

The command processor (version 1.4.3, which has not yet been released) has been restructured, and a number of problems in it fixed.

The command processor is now driven by a single table of commands, which gives the handlers for each command and the text for the `help` command, so the help can no longer be out of step with the commands that exist.  The code is split into several files (`SerialCommand*.cpp`), and the implementation of repeated patterns (error reporting, confirmation of changes, parsing of parameters) is shared.  The firmware is about 4.5KB smaller in total (even with the new checks and messages), and uses no more RAM.

Changes that affect users of the command interface (serial or WiFi):

* Commands, and the keywords inside them, now have to match whole words.  Previously, things like `acceptable`, `otaX`, `ssid apple` or `algorithm nonexistent` were taken as `accept`, `ota`, `ssid ap` and `algorithm none`.  A command that requires parameters, but is given none, reports its usage; one that takes no parameters reports an error if given some.
* Numeric parameters are checked strictly, rather than anything that isn't a number being taken as zero.  In particular, `erase` and `transfer` with a missing or bad file number are errors, rather than acting on file 0; `ssid ap` with no SSID no longer sets the SSID to "ap"; the SSID must be 1-32 characters; the `invert` port must be 1 or 2 (the setting is intentionally not saved); and the UDP bridge port is range checked properly.
* The `sizes` command (which did the same as `status`) and the `webserver debug` command (which did the same as `verbose on|off webserver`) have been removed.  The `catalog` command is now listed in the help, which also lists the valid subsystems for `verbose`, and the correct syntax for `invert`.  `passthrough` remains intentionally unlisted.
* `webserver on|off` can now be given without the join delay, retries, and timeout, which are kept as they were.
* `upload on <server port timeout interval duration>` now enables uploads as well as setting the parameters, and server addresses that start with "on" or "off" now work.  The specification is checked more carefully.
* `auth` reports the token and the certificate separately (it previously reported nothing if either was missing), and `auth` with bad parameters reports an error rather than also reporting the current values.  On WiFi, the response always has the token and then the certificate, empty if not set.
* `restart` closes the log files before restarting (as `stop` does).  `wireless on` and `wireless off` now start and stop the upload manager as well as the UDP bridge.
* Commands that change the configuration now confirm the change on the serial interface (and, as before, return the new configuration on WiFi).  Errors that were previously only written to the serial port are now also reported to a WiFi client with an appropriate status code.
* A serial command that is too long for the input buffer is now rejected with an error, rather than being truncated and then executed, and the serial port is now read faster, so that pasted commands are less likely to be lost.
* The parameters of commands that contain secrets (`password`, `auth`, `setup`, and `lab defaults`) are no longer copied to the serial console when the command is executed.

Fixes outside the command processor that were found along the way: the memory used for command assembly (`IncBuffer`) was released incorrectly, and the JSON conversion helper could loop forever if the logger ran out of memory.

The `release` build environment now has an explicit `-Os` optimisation flag: with current versions of the platform and framework, the default is no optimisation, which makes the firmware too big for the flash partition.

A tool for recording and comparing transcripts of the command interface, which was used to check these changes on a logger, is in `test/command_transcript.py`.

## Firmware 1.7.0

Firmware 1.7.0 addresses multiple issues in the repository, including:

* [Issue 110](https://github.com/CCOMJHC/WIBL/issues/110), which changes the filename structure for raw files to include a fixed extension (e.g., "raw00000.wbl") rather than encoding the filename in the extension.  In addition to allowing for more files, this avoids problems in processing later.

* [Isssue 81](https://github.com/CCOMJHC/WIBL/issues/81), which adds the talker ID from any NMEA2000 message for which it's defined into the output file, allowing for post-processing filtering of talkers (if one is generating bad or inconsistent data).  This steps the firmware serialiser to v. 1.4, which then ripples through the Python core code for reading the binary file format.

* [Issue 56](https://github.com/CCOMJHC/WIBL/issues/56), which notes that the logger takes longer to boot when there are more log files on the SD card.  This was due to the logger not serialising the contents of the inventory cache to the SD card, which meant that the cache had to be reconstructed on each boot.  The code now persists the cache to the SD card (so that it travels with the log files), reloads the cache on boot and then checks to ensure that it is consistent with the contents of the SD card (e.g., if files have been added or removed since the last serialisation).

* [Issue 90](https://github.com/CCOMJHC/WIBL/issues/90) notes that the status LED(s) on the logger are not entirely consistent.  The current code has reset the colours used for "card full", shows all LEDs on (or white if an RGB LED is used) for booting, and provides rate limiting for the "data writing" indicator so that a fast data source (e.g., the IMU) don't keep the LED on permanently.

* [Issue 100](https://github.com/CCOMJHC/WIBL/issues/100) was contributed by Andrew Schofield of SeaID, and notes that if there are bad input characters on the NMEA0183 channel, reporting that they're bad can result in the code spending a lot of time writing the system log file on the SD card, which in turn starves the run-loop for other things (including making sure that the web server stays responsive).  The code now counts the number of faults that are happening on the input channels, and reports an aggregate every 5000ms.  The code also rationalises what gets written to the syslog file.  This steps the NMEA0183 logger version to 1.1.0.

* [Issue 94](https://github.com/CCOMJHC/WIBL/issues/94) reported a bug in the generation of the JSON formatted catalogue output file on the SD card (when exporting an archive of all logger files) which generated bad data.  This was caused by the underlying JSON library, which concatenated content into the output buffer on serialisation, rather than overwriting.

* [Issue 98](https://github.com/CCOMJHC/WIBL/issues/98) requested new functionality to allow the logger to record (in binary format for post-processing parsing) an arbitrary list of NMEA2000 packets.  The code now allows the user to specify a list of PGNs to record, and augments the output file format to provide a message to record the PGNs being recorded (at the start of the file) and another to record the binary packets (along with the interpreted PGN for reference) for each input packet being recorded.  This steps the NMEA2000 logger version to 1.2.0.

## Firmware 1.6.2

Firmware 1.6.2 addresses [issue 107](https://github.com/CCOMJHC/WIBL/issues/107) in the repository, where the size of the JSON documents being constructed in the firmware were getting to the size where they took up enough memory that they caused problems when generating SSL connections during upload.  This also seemed to have significantly slowed down the webserver, so this version of the firmware should show much snappier connections on the server as a (very welcome) side effect.

In addition to managing the memory better in the firmware, the modifications here change the status message so that it no longer provides all of the file information (names, sizes, checksums, etc.)  The code adds a "catalog" command that now provides this information; the "snapshot catalog" command can also be used to generate this information as a file that can be downloaded using the standard browser mechanism.

The [original PR](https://github.com/CCOMJHC/WIBL/pull/108) for this (which is used here with slight adjustments for the upload server end of the connection) was contributed by the awesome team at [Spatialnetics](https://spatialnetics.com).

## Firmware 1.6.1

Firmware 1.6.1 addresses [issue 85](https://github.com/CCOMJHC/WIBL/issues/85) in the repository, which is a bug in the generation of "last known good" data in the JSON response to the "status" command, which shows up as failure to parse the JSON in the JavaScript.  A consequence of this is that the hardware data simulator required updates to (a) add a Depth datagram in the NMEA2000 output (fixed depth rather than fully simulated like the NMEA0183 output), and (b) flushing of buffers to ensure that NMEA0183 messages are sent correctly on the GGA/ZDA channel without problems.

The firmware also revises the supply voltage monitoring for hardware v 2.5.1, which now initiates an emergency shutdown if the voltage drops below 6V (the minimum for keeping the system running is about 4.5-5V, depending on the SMPS used).  The supply voltage is now included in the "status" command output, and is reflected in the logger's website (on the main page and status page).

Note that, in conjunction with v2.5.1 hardware, we recommend that users blow the e-fuses to configure the ESP32 flash LDO voltage regulator configuration rather than allowing the system to attempt to determine the value at boot using the boot-strapping pins.  With the `esptool` Python package installed (typically in `${HOME}/.platformio/packages/tool-esptoolpy`, installable into the current environment with `pip install .`), this can be done by putting the logger into download mode, and executing the command:

```sh
cd ${HOME}/.platformio/packages/tool-esptoolpy
python espefuse.py -c auto -p PROGRAMMERDEV set_flash_voltage 3.3V
```

with `PROGRAMMERDEV` set to the device used to talk to the serial programmer (or COM port for Windows), e.g., `/dev/cu.usbserial-0001` or equivalent.

## Firmware 1.6.0

Firmware 1.6.0 addresses [issue 76](https://github.com/CCOMJHC/WIBL/issues/76) in the repository, dealing with bulk download of log files.  This is a much more practical solution than having to download files one by one if there isn't the opportunity to upload automatically.  The code uses a lightweight library to generate a GZip-ed TAR file from the log directory, and then streams it directly (without an intermediate file).  In the JavaScript for the logger's website, the "Download All Log Files" button (on the status page) provides user-level access to this functionality.  Due to performance limitations and WiFi transfer speed, this may take some time...

Details:

* __Archive Endpoint__.  The firmware webserver now supports http://wibl.local/archive as an endpoint, which triggers the code to use the [ESP32-targz](https://github.com/tobozo/ESP32-targz) library to wrap up the contents of `/sdmmc/logs` and stream them through a tar/gz packer, marking them as "downloads" so that the browser automatically provides a "save as" dialogue box.  The suggested name is set to the logger's unique ID (+ ".tgz"), or `wibl-logs.tgz` if that's not set (or still set to the default value).  Since the total size of the download after compression isn't know to start with, the code uses "chunked" mode to allow small buffers of data to be transferred as the underlying library is ready.

* __Command Processor__.  The code adds the `snapshot archive` command, which generates the standard catalogue, configuration, and defaults JSON files in `/sdmmc/logs` and then returns JSON with URL set to the archive endpoint so that this can be changed dynamically if required.  This ensures that the contents of the log directory are current before a download is started.  This moves the command processor version to 1.4.1 (which requires modifications to the default JSON configuration and the JavaScript for the website so that this matches the compiled-in version).

* __JavaScript/Website__.  The HTML for the status page now includes a button to download all of the log files, with the associated JavaScript triggering the `snapshot archive` command (to update the contents of the log directory as above) before pointing the source of the download frame at the URL returned (i.e., the archive endpoint).  The streamed data is marked as "attachment", so any modern browser should automatically generate a "save as" box and allow the result to be saved to local store.

* __Web Server__.  In order to allow the tar/gz library to stream data, the code needs access to the underlying client pointer and other protected methods, and therefore the code derives a sub-class that provides this access, and support code to allow streaming of data via the tar/gz library.  The output stream also requires access to the web server so that it can correctly format the chunks for HTTP/1.1; a `Stream` sub-class provides a faked `write()` method that redirects to the web server's `sendContent()` method so that the tar/gz library doesn't need any special modification to make this work.

* __Partioning__.  Adding in the tar/gz library and compiling in the supporting code means that the firmware size increased slightly.  The partition file has therefore been updated to provide a little more space (0x170000 = 1,507,328 = 1.4375 MB) per image, reducing the file system space to 0x100000 = 1048576 = 1.00 MB.  Since the website and NVRAM configuration parameters are significantly smaller than this (approximately 130 kB), that's still plenty of space.

## Firmware 1.5.5

Firmware 1.5.5 includes the following changes:

* __Multicast DNS Support__.  The firmware instantiates a multicast DNS responder when the WiFi interface starts, so that the logger can be found using the `name.local` protocol on any supporting browser (that's most of them now).  This works in AP or Station mode, and means that you don't need to know the IP address of the logger to find it.  The mDNS name is a parameter (set with `mdns` command to the logger, or the firmware website configuration page, or corresponding JSON).
* __Default Unique ID__.  The logger now declares the unique ID for the logger to be a fixed (but invalid) string (`TNODEID` by default), since the previous version (`wibl-logger`) caused apparent failure of the generation mechanism in the firmware website (detail: having a hyphen in the name tells the JavaScript that it's a valid UUID and therefore shouldn't be changed!).
* __Website Icon__.  The firmware website now includes a mechanism to store a small icon (favicon.ico) that most browsers will attempt to show in the tab used for the logger pages.

## Firmware 1.5.4

Firmware 1.5.4 includes the following changes:

* __Management Website Error Reporting__.  This adds reporting of errors (as modal dialog boxes) to the management website so that, e.g., bad JSON files don't cause silent failure in the JavaScript (the JSON is parsed so that it can be stringified) that causes confusion for the user (i.e., the upload appears to fail, but there's no clue as to why).
* __Management Website Consistency__.  With previous versions of the management website, the configuration JSON was parsed in order from top to bottom of the HTML page.  If the JSON was not in the correct format, this could cause some of the elements in the display to be replaced with default values (often "undefined"), invalidating the configuration, before the parsing failed.  This version of the firmware parses the enable elements first, making it much more likely that a bad configuration file will be detected early.
* __Consistent Logger Addressing__.  Previous version of the management website JavaScript used a fixed address for the logger when attempting to connect to the REST endpoint for commands.  On the logger's own WAP, this was sufficient, but it fails when the logger joins another WAP as a station.  The code now uses the `location.host` property in JavaScript to parse out the host's name or IP address, and assembles the endpoint URL from there, ensuring that the code adapts to the logger's environment.

## Firmware 1.5.3

Firmware 1.5.3 includes the following changes:

* __WiFi Password Length Checks__.  Fixes an oversight (i.e., an exploitable bug that we don't want to see in practice) in the length of the password set for AP or station mode: if the user provided a password shorter than eight characters or longer than 64 when using the debug version of the firmware, the underlying WiFi library fails the password, but then fails a debug `assert()` which caused the firmware to enter into a reboot loop of death, bricking the logger until the entire flash memory was erased and rebuilt!
* __File Patching__.  Ah, Windows ...  It turns out that on Windows systems there isn't a `patch` command, and so the auto-patching of the WebServer.cpp code (to revert the "fix" for Chrome that forces you to attempt to complete the entire HTTP call within a single callback) doesn't work---but claims that it did.  This release of firmware uses an entirely Python patch utility so that it's platform agnostic.  Much thanks to Ashok Anjappa at CHS Pacific to help us work out what was really going on here.
* __HTTP Response MIME Code__.  Since the firmware now responds to all commands with JSON data, the MIME response header in the HTTP should always be "application/json".  It now is.

## Firmware 1.5.2

Firmware 1.5.2 includes the following changes:

* Fixes bug in logger website status script where status would not be updated once the logger was running for more than 1 day
* Updates NMEA2000-library from version 4.17.2 to 4.21.5
* Updates Arduino_LSM6DS3 from version 1.0.0 to 1.0.3
* Updates ArduinoJson from version 6.20.1 to 6.21.5
* Build updates:
  * Pins espressif32 platform version to version 6.4.0
  * Pin all library versions
  * Add automated patching of platformio package files

## Firmware 1.5.1

Firmware 1.5.1 is a bug-fix for "last known good" data reporting in the firmware website.

## Firmware 1.5.0

Firmware 1.5.0 includes the following additions:

* __Internal website__.  The logger can now host its own configuration and manipulation software, providing these to any browser as a mixture of HTML/CSS/JavaScript.  Data download is through normal browser download mechanisms by exposing the log files as a static website and providing download links as part of the website status page.  This makes the logger self-hosting.
* __Data Integrity__.  Monitoring for the latest time/position/depth on NMEA0183 and NMEA2000 inputs so that the status page on the internal website can demonstrate whether the logger is receiving data (ideal for installation, but also good for debugging while underway).
* __Auto-upload__.  If the logger is connected to a network that has internet connection, it can now be configured to automatically connect to a server to upload log files, using TLS for the connection and HTTP BasicAuth for authentication.  The upload events happen at a fixed interval, and run for a fixed duration (or until all of the files are transferred) so that the code doesn't dominate the logger's functionality while uploading.  A separate timeout parameter ensures the system doesn't halt if the server isn't available.
* __Data Monitoring__.  Ability to include algorithm requests dynamically based on the data being captured.  This resolves the issue to "no data" values in NMEA2000 inputs causing chaos in post.
* JSON output for all commands when using the WiFi interface.  This includes error messages as a JSON response with just a "messages" tag and an array of strings.
* A consistently reported firmware version in configuration and status information.
* Addition of NVM storage for an upload token (e.g., for an API key).
* "/heartbeat" API endpoint on the logger's WiFi interface now generates a full status message, rather than just the serial number of the logger.
* Console logs are now limited to a fixed (compile-time) size, but will rotate three stages (grandparent-parent-child) to preserve a little more history.
* Scales, metadata, NMEA0183 filters, and algorithm requests are now all stored as JSON data int the NVM, rather than as plain-text files.
* The status command now provides the URL at which to find each log file, as well as size, MD5 hash, ID number, and upload count.
* New command "snapshot" to generate a snapshot of the running configuration, default configuration, or file catalog as files on the SD card so that they can be downloaded to local storage on a mobile device.  The JSON response is the URL at which to find the snapshot.  The internal website implements this functionality through GUI buttons.
* New command "upload" to control auto-upload of log files.
* New command "auth" to control auto-upload authentication artifacts.
* Ability to specify more than one NMEA0183 sentence recognition string in "accept" command in a single command.

Note that this release also updates the command processor version to 1.4.0.
