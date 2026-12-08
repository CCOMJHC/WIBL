##\file LoggerFile.py
# \brief Library objects for reading Seabed 2030 data logger files
#
# The Seabed 2030 low-cost logger generates files from NMEA2000 onto the SD card in
# fairly efficient binary format, with a timestamp from the local machine.  The code
# here unpacks this format and makes the data available.
#
# Copyright 2020 Center for Coastal and Ocean Mapping & NOAA-UNH Joint
# Hydrographic Center, University of New Hampshire.
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights to use,
# copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software,
# and to permit persons to whom the Software is furnished to do so, subject to
# the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
# EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
# OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
# NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
# HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
# WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
# FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE
# OR OTHER DEALINGS IN THE SOFTWARE.

from abc import ABC, abstractmethod
from typing import Any
import struct
import io
import json

from .base import (
    SpecificationError,
    PacketTranscriptionError,
    temp_to_celsius,
    pressure_to_mbar,
    angle_to_degs,
    PacketTypes,
    PacketFactoryBase, LoggerFileBase
)

## Definition of major version of the file format represented by this description
WIBL_FILE_VERSION_MAJOR = 1
## Definition of minor version of the file format represented by this description
WIBL_FILE_VERSION_MINOR = 5

## Abstract base class for data packets from the WIBL raw data file.
#
# This abstract base class provides core services for the data packets being read from the
# WIBL raw data file.  This version was introduced in v 1.5 of the file, which eliminated the
# real-time estimates of date/time from packets (since we don't use them in post and therefore
# don't need to store them).  This class also implements the DataPacket protocol and therefore
# can be returned from the PacketFactoryBase
class BaseDataPacket(ABC):
    def __init__(self, elapsed: int) -> None:
        self.elapsed = elapsed

    def elapsedcount(self) -> int:
        return self.elapsed

    def setelapsedcount(self, count: int) -> None:
        self.elapsed = count

    def get(self, key: str) -> Any|None:
        return getattr(self, key, None)

    @abstractmethod
    def payload(self) -> bytes:
        ...

    @abstractmethod
    def id(self) -> int:
        ...

    @abstractmethod
    def name(self) -> str:
        ...

    def serialise(self, f: io.BufferedWriter) -> None:
        buffer = self.payload()
        id = self.id()
        f.write(id.to_bytes(4, 'little'))
        f.write(len(buffer).to_bytes(4, 'little'))
        f.write(buffer)

    def __str__(self) -> str:
        rtn = f'[{self.elapsed} µs elapsed]'
        return rtn

## Implementation of the SystemTime NMEA2000 packet
#
# This retrieves the timestamp, logger elapsed time, and time source for a SystemTime packet serialised into the file.
#
class SystemTime(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Initialise the SystemTime packet with date/time of reception, and logger elapsed time
    #
    # This picks out the date and timestamp for the packet (which is the indicated real time in the packet itself), and
    # then the logger elapsed time and data source (u16, double, u32, u8), total 15B.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes buffer from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (utc_date, utc_seconds, elapsed_time, talker_id, data_source) = struct.unpack('<HdQBB', buffer)
        ## Source of the timestamp (see documentation for decoding, but at least GNSS)
        self.date = utc_date
        self.timestamp = utc_seconds
        self.data_source = data_source
        self.talker_id = talker_id
        super().__init__(elapsed_time)

    ## Generate a synthetic packet based on keywords
    #
    # This generates a synthetic packet based on keywords.  The expected keywords are:
    #   'elapsed':          Elapsed time (ms) since logger boot
    #   'date':             Estimated real-world date string for packet (yyyy-mm-dd)
    #   'timestamp':        Estimated real-world timestasmp for packet (seconds since midnight)
    #   'talker_id':        Talker ID number for the message (as if on a NMEA2000 bus)
    #   'data_source':      Source for time information (see Wiki for details)
    def data_constructor(self, **kwargs) -> None:
        try:
            self.date = kwargs['date']
            self.timestamp = kwargs['timestamp']
            self.data_source = kwargs['data_source']
            self.talker_id = kwargs['talker_id']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e
    
    def payload(self) -> bytes:
        buffer = struct.pack('<HfQBB', self.date, self.timestamp, self.elapsed, self.talker_id, self.data_source)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.SystemTime.value

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'SystemTime'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}:  source = {self.data_source}'
        return rtn

## Implementation of the Attitude NMEA2000 packet
#
# The attitude message contains estimates of roll, pitch, and yaw of the ship, without any indication of where the data
# is coming from.  Consequently, the data is just reported directly.
class Attitude(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    ## Initialise the Attitude packet with reception timestamp, and raw data
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # raw attitude data (u16, double, double, double, double), total 34B.  Attitude values are in radians.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes byffer from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, yaw, pitch, roll) = struct.unpack("<QBddd", buffer)
        self.talker_id = talker_id
        ## Yaw angle of the ship, radians (+ve clockwise from north)
        self.yaw = yaw
        ## Pitch angle of the ship, radians (+ve bow up)
        self.pitch = pitch
        ## Roll angle of the ship, radians (+ve port up)
        self.roll = roll
        super().__init__(elapsed_time)

    def payload(self) -> bytes:
        buffer = struct.pack('<QBddd', self.elapsed, self.talker_id, self.yaw, self.pitch, self.roll)
        return buffer
    
    ## Generate a synthetic packet based on keywords
    #
    # This generates a synthetic packet based on keywords.  The expected keywords are:
    #   'elapsed':     Elapsed time (ms) since logger boot
    #   'date':             Estimated real-world date string for packet (yyyy-mm-dd)
    #   'timestamp':        Estimated real-world timestasmp for packet (seconds since midnight)
    #   'talker_id':        Talker ID number for the message (as if on a NMEA2000 bus)
    #   'yaw':              Yaw angle (radians, +ve clockwise from north)
    #   'pitch':            Pitch angle (radians, +ve bow up)
    #   'roll':             Roll angle (radians, +ve port up)
    def data_constructor(self, **kwargs) -> None:
        try:
            self.talker_id = kwargs['talker_id']
            self.yaw = kwargs['yaw']
            self.pitch = kwargs['pitch']
            self.roll = kwargs['roll']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    def id(self) -> int:
        return PacketTypes.Attitude.value

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Attitude'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: yaw = {angle_to_degs(self.yaw)} deg, pitch = {angle_to_degs(self.pitch)} deg, roll = {angle_to_degs(self.roll)} deg'
        return rtn

## Implement the Observed Depth NMEA2000 message
#
# The depth message includes the observed depth, the offset that needs to be applied to it either for rise from the keel
# or waterline, and the maximum depth that can be observed (allowing for some filtering).
class Depth(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    ## Initialise the Depth packet with reception timestamp and raw data
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # raw depth, offset, and range data (u16, double, double, double, double) for 34B total.  Depths are in metres
    #
    # \param self   Pointer to the object
    # \param buffer Bytes buffer from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, depth, offset, range) = struct.unpack('<QBddd', buffer)
        self.talker_id = talker_id
        ## Observed depth below transducer, metres
        self.depth = depth
        ## Offset for depth, metres.
        # This is an offset to apply to reference the depth to either the water surface, or the keel.  Positive
        # values imply that the correction is for water surface to transducer; negative implies transducer to keel
        self.offset = offset
        ## Maximum range of observation, metres
        self.range = range
        super().__init__(elapsed_time)

    def payload(self) -> bytes:
        buffer = struct.pack('<QBddd', self.elapsed, self.talker_id, self.depth, self.offset, self.range)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.Depth.value
    
    ## Generate a synthetic packet based on keywords
    #
    # This generates a synthetic packet based on keywords.  The expected keywords are:
    #   'elapsed':     Elapsed time (ms) since logger boot
    #   'date':             Estimated real-world date string for packet (yyyy-mm-dd)
    #   'timestamp':        Estimated real-world timestasmp for packet (seconds since midnight)
    #   'talker_id':        Talker ID number for the message (as if on a NMEA2000 bus)
    #   'depth':            Depth indicated (m)
    #   'offset':           Offset applied to the depth before reporting (m)
    #   'range':            Maximum range of the echosounder (m)
    def data_constructor(self, **kwargs) -> None:
        try:
            self.talker_id = kwargs['talker_id']
            self.depth = kwargs['depth']
            self.offset = kwargs['offset']
            self.range = kwargs['range']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Depth'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: depth = {self.depth}m, offset = {self.offset}m, range = {self.range}m'
        return rtn

## Implement the Course-over-Ground Rapid NMEA2000 message
#
# The Course-over-ground/Speed-over-ground message is sent more frequently that most, and contains estimates of the
# current course and speed.
class COG(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    ## Initialise the COG-SOG packet with reception timestamp and raw data
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # course/speed over ground (u16, double, double, double) for 26B total.  Course is in radians, speed in m/s.
    #
    # \param self   Pointer to the objet
    # \param buffer Bytes buffer from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, courseOverGround, speedOverGround) = struct.unpack('<QBdd', buffer)
        self.talker_id = talker_id
        ## Course over ground (radians)
        self.courseOverGround = courseOverGround
        ## Speed over ground (m/s)
        self.speedOverGround = speedOverGround
        super().__init__(elapsed_time)
    
    def payload(self) -> bytes:
        buffer = struct.pack('<QBdd', self.elapsed, self.talker_id, self.courseOverGround, self.speedOverGround)
        return buffer

    def id(self) -> int:
        return PacketTypes.COG.value
    
    ## Generate a synthetic packet based on keywords
    #
    # This generates a synthetic packet based on keywords.  The expected keywords are:
    #   'elapsed':     Elapsed time (ms) since logger boot
    #   'date':             Estimated real-world date string for packet (yyyy-mm-dd)
    #   'timestamp':        Estimated real-world timestasmp for packet (seconds since midnight)
    #   'talker_id':        Talker ID number for the message (as if on a NMEA2000 bus)
    #   'cog':              Course over ground (CW from north), radians
    #   'sog':              Speed over ground (m/s)
    def data_constructor(self, **kwargs) -> None:
        try:
            self.talker_id = kwargs['talker_id']
            self.courseOverGround = kwargs['cog']
            self.speedOverGround = kwargs['sog']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Course Over Ground'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: course over ground = {angle_to_degs(self.courseOverGround)} deg, speed over ground = {self.speedOverGround} m/s'
        return rtn

## Implement the GNSS observation NMEA2000 message
#
# The GNSS observation message contains a single GNSS observation from a receiver on the ship (multiple receivers are
# possible, of course).  This contains all of the usual suspects that would come from a GPGGA message in NMEA0183, but
# has better information on correctors, and methods of correction, which are preserved here.
class GNSS(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    ## Initialise the GNSS packet with real time timestamp and raw data
    #
    # This picks out the raw data, including the validity time of the original message, including the latitude,
    # longitude, altitude, receiver type, receiver method, number of SVs, horizontal DOP, position DOP, geoid sep.,
    # number of reference stations, reference station type, reference station ID, and correction age, as
    # (u16, double, double, double, double, u8, u8, u8, double, double, double, u8, u8, u16, double) for
    # 73B total.  Latitude, longitude are in degrees; altitude, separation are metres; others are integers that are
    # mapped enum values for the receiver type (GPS, GLONASS, Galileo, etc.) and so on.  See Wiki for definitions.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes buffer from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (sys_elapsed, talker_id, date, timestamp, latitude, longitude, altitude,
         receiverType, receiverMethod, numSVs, horizontalDOP, positionDOP, separation, numRefStations, refStationType,
         refStationID, correctionAge) = struct.unpack('<QBHddddBBBdddBBHd', buffer)
        self.talker_id = talker_id
        ## In-message date (days since epoch)
        self.msg_date = date
        ## In-message timestamp (seconds since midnight)
        self.msg_timestamp = timestamp
        ## Latitude of position, degrees
        self.latitude = latitude
        ## Longitude of position, degrees
        self.longitude = longitude
        ## Altitude of position, metres
        self.altitude = altitude
        ## GNSS receiver type (e.g., GPS, GLONASS, Beidou, Galileo, and some combinations)
        self.receiverType = receiverType
        ## GNSS receiver method (e.g., C/A, Differential, Float/fixed RTK, etc.)
        self.receiverMethod = receiverMethod
        ## Number of SVs in view
        self.numSVs = numSVs
        ## Horizontal dilution of precision (unitless)
        self.horizontalDOP = horizontalDOP
        ## Position dilution of precision (unitless)
        self.positionDOP = positionDOP
        ## Geoid-ellipsoid separation, metres (modeled)
        self.separation = separation
        ## Number of reference stations used in corrections
        self.numRefStations = numRefStations
        ## Reference station receiver type (as for receiverType)
        self.refStationType = refStationType
        ## Reference station ID number
        self.refStationID = refStationID
        ## Age of corrections, seconds
        self.correctionAge = correctionAge
        super().__init__(sys_elapsed)
    
    def payload(self) -> bytes:
        buffer = struct.pack('<QBHddddBBBdddBBHd',  self.elapsed, self.talker_id,
                                                    self.msg_date, self.msg_timestamp,
                                                    self.latitude, self.longitude, self.altitude, self.receiverType, self.receiverMethod,
                                                    self.numSVs, self.horizontalDOP, self.positionDOP, self.separation,
                                                    self.numRefStations, self.refStationType, self.refStationID, self.correctionAge)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.GNSS.value

    ## Generate a synthetic packet based on keywords
    #
    # This generates a synthetic packet based on keywords.  The expected keywords are:
    #   'elapsed':     Elapsed time (ms) since logger boot
    #   'date':             Estimated real-world date string for packet (days since epoch))
    #   'timestamp':        Estimated real-world timestasmp for packet (seconds since midnight)
    #   'talker_id':        Talker ID number for the message (as if on a NMEA2000 bus)
    #   'msg_date':         Message's claimed date string for data (days since epoch)
    #   'msg_timestamp':    Message's claimed timestasmp for data (seconds since midnight)
    #   'latitude':         Latitude of antenna phase centre (degrees)
    #   'longitude':        Longitude of antenna phase centre (degrees)
    #   'altitude':         Altitude of antenna phase centre (m)
    #   'rx_type':          Receiver type (see Wiki for details)
    #   'rx_method':        Receiver method (see Wiki for details)
    #   'num_svs':          Number of SVs in sight for position fix
    #   'horizontal_dop':   Horizontal Dilution of Position estimate
    #   'position_dop':     Position Dilution of Position estimate
    #   'sep':              Geoidal separation at current position (m)
    #   'n_refs':           Number of reference stations in use
    #   'refs_type':        Reference station type
    #   'refs_id':          Reference station ID
    #   'correction_age':   Age of the last set of aiding corrections being used
    #
    # Note that the specification provides for there to be more than one reference station, but apparently
    # only allows for one reference station type and ID to be given.  It's not clear how you would choose
    # which one you reported, or how you'd report more than one.
    def data_constructor(self, **kwargs) -> None:
        try:
            self.talker_id = kwargs['talker_id']
            self.msg_date = kwargs['msg_date']
            self.msg_timestamp = kwargs['msg_timestamp']
            self.latitude = kwargs['latitude']
            self.longitude = kwargs['longitude']
            self.altitude = kwargs['altitude']
            self.receiverType = kwargs['rx_type']
            self.receiverMethod = kwargs['rx_method']
            self.numSVs = kwargs['num_svs']
            self.horizontalDOP = kwargs['horizontal_dop']
            self.positionDOP = kwargs['position_dop']
            self.separation = kwargs['sep']
            self.numRefStations = kwargs['n_refs']
            self.refStationType = kwargs['refs_type']
            self.refStationID = kwargs['refs_id']
            self.correctionAge = kwargs['correction_age']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'GNSS'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        summary = io.StringIO()
        summary.write(super().__str__())
        summary.write(f' talker: {self.talker_id}, {self.name()}: in-message date = {self.msg_date} days, in-message time = {self.msg_timestamp} s., ')
        summary.write(f'latitude = {self.latitude} deg, longitude = {self.longitude} deg, altitude = {self.altitude} m, ')
        summary.write(f'GNSS type = {self.receiverType}, GNSS method = {self.receiverMethod}, ')
        summary.write(f'num. SVs = {self.numSVs}, ')
        summary.write(f'horizontal DOP = {self.horizontalDOP}, position DOP = {self.positionDOP}, ')
        summary.write(f'Geoid separation = {self.separation}m, number of ref. stations = {self.numRefStations}, ')
        summary.write(f'ref. station type = {self.refStationType}, ref. station ID = {self.refStationID}, correction age = {self.correctionAge}')
        summary.seek(0)
        return summary.read()

## Implement the Environment NMEA2000 message
#
# The Environment message was originally used to provide a combination of temperature, humidity, and pressure, but has
# since been deprecated in favour of individual messages (which also have the benefit of preserving the source information
# for the pressure data).  These are also supported, but this is provided for backwards compatibility.
class Environment(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
        
    ## Initialise the Environment packet
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # temperature (and source), humidity (and source), and pressure information as (u16, double, u8, double, u8, double,
    # double) for 36B total.  Temperature is Kelvin, humidity is %, pressure is Pascals.  The temperature and humidity
    # sources are enums (see Wiki for details); some filtering on allowed sources can happen at the logger, so not all
    # data might make it here from the NMEA2000 bus.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes buffer from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, tempSource, temperature, humiditySource, humidity, pressure) = \
            struct.unpack('<QBBdBdd', buffer)
        self.talker_id = talker_id
        ## Source of temperature information (e.g., inside, outside)
        self.tempSource = tempSource
        ## Current temperature, Kelvin
        self.temperature = temperature
        ## Source of humidity information (e.g., inside, outside)
        self.humiditySource = humiditySource
        ## Relative humidity, percent
        self.humidity = humidity
        ## Current pressure, Pascals.
        # The source information for pressure information is not provided, so presumably this is meant to be
        # atmospheric pressure, rather than something more general.
        self.pressure = pressure
        super().__init__(elapsed_time)

    def payload(self) -> bytes:
        buffer = struct.pack('<QBBdBdd', self.elapsed, self.talker_id,
                             self.tempSource, self.temperature, self.humiditySource, self.humidity, self.pressure)
        return buffer

    def id(self) -> int:
        return PacketTypes.Environment.value

    ## Generate a synthetic packet from keyword descriptions
    #
    # This generates a synetic packet from keywords.  Expected keywords are:
    #   'elapsed': Elapsed time (ms) since logger boot
    #   'date':         Real-world date associated with the data (days since epoch)
    #   'timestamp':    Real-world time associated with the data (seconds since midnight)
    #   'talker_id':    Talker ID number for the message (as if on a NMEA2000 bus)
    #   'temp':         Temperature (C)
    #   'temp_source':  Source of temperature (see Wiki for details)
    #   'humidity':     Relative humidity (%)
    #   'humid_source': Source of humidity (see Wiki for details)
    #   'pressure':     Pressure (Pa)
    def data_constructor(self, **kwargs) -> None:
        try:
            self.talker_id = kwargs['talker_id']
            self.tempSource = kwargs['temp_source']
            self.temperature = kwargs['temp']
            self.humiditySource = kwargs['humid_source']
            self.humidity = kwargs['humidity']
            self.pressure = kwargs['pressure']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Environment'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: temperature = {temp_to_celsius(self.temperature)} ºC (source {self.tempSource}),  humidity = {self.humidity}% (source {self.humiditySource}), pressure = {pressure_to_mbar(self.pressure)} mBar'
        return rtn

## Implement the Temperature NMEA2000 message
#
# The Temperature message can serve a number of purposes, carrying temperature information for a variety of different
# sensors on the ship, including things like bait tanks and reefers.  The information is, however, always qualified
# with a source designator.  Some filtering of messages might happen at the logger, however, which means that not all
# temperature messages make it to here.
class Temperature(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Initialise the Temperature message
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # temperature source and temperature as (u16, double, u8, double) for 19B total.  Temperature source is a mapped
    # enum (see Wiki for details); temperature is Kelvin, so it's always positive.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes object from which to unpack binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, tempSource, temperature) = struct.unpack('<QBBd', buffer)
        self.talker_id = talker_id
        ## Source of temperature information (e.g., water, air, cabin)
        self.tempSource = tempSource
        ## Temperature of source, Kelvin
        self.temperature = temperature
        super().__init__(elapsed_time)

    def payload(self) -> bytes:
        buffer = struct.pack('<QBBd', self.elapsed, self.talker_id,
                             self.tempSource, self.tempSource)
        return buffer

    def id(self) -> int:
        return PacketTypes.Temperature.value
    
    ## Generate a synthetic packet from keyword descriptions
    #
    # This generates a synetic packet from keywords.  Expected keywords are:
    #   'elapsed': Elapsed time (ms) since logger boot
    #   'date':         Real-world date associated with the data
    #   'timestamp':    Real-world time associated with the data
    #   'talker_id':    Talker ID number for the message (as if on a NMEA2000 bus)
    #   'temp':         Temperature (C)
    #   'temp_source':  Source of temperature (see Wiki for details)
    def data_constructor(self, **kwargs) -> None:
        try:
            self.talker_id = kwargs['talker_id']
            self.tempSource = kwargs['temp_source']
            self.temperature = kwargs['temp']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Temperature'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: temperature = {temp_to_celsius(self.temperature)} ºC (source {self.tempSource})'
        return rtn

## Implement the Humidity NMEA2000 message
#
# The Humidity message can serve a number of purposes, carrying humidity information for a variety of different sensors
# on the ship, including interior and exterior.  The information is, however, always qualified with a source designator.
# Some filtering of messages might happen at the logger, however, which means that not all humidity messages make it
# to here.
class Humidity(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Initialise the Humidty message
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # humidity source and humidity as (u16, double, u8, double) for 19B total.  Humidity source is a mapped enum (see
    # Wiki for details); humidity is a relative percentage.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes object from which to unpack the binary data
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, humiditySource, humidity) = struct.unpack('<QBBd', buffer)
        self.talker_id = talker_id
        ## Source of humidity (e.g., inside, outside)
        self.humiditySource = humiditySource
        ## Humidity observation, percent
        self.humidity = humidity
        super().__init__(elapsed_time)
    
    def payload(self) -> bytes:
        buffer = struct.pack('<QBBd', self.elapsed, self.talker_id, self.humiditySource, self.humidity)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.Humidity.value
    
    ## Generate a synthetic packet from keyword descriptions
    #
    # This generates a synetic packet from keywords.  Expected keywords are:
    #   'elapsed': Elapsed time (ms) since logger boot
    #   'date':         Real-world date associated with the data
    #   'timestamp':    Real-world time associated with the data
    #   'talker_id':    Talker ID number for the message (as if on a NMEA2000 bus)
    #   'humidity':     Relative humidity (%)
    #   'humid_source': Source of humidity (see Wiki for details)
    def data_constructor(self, **kwargs):
        try:
            self.talker_id = kwargs['talker_id']
            self.humiditySource = kwargs['humid_source']
            self.humidity = kwargs['humidity']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Humidity'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: humidity = {self.humidity} % (source {self.humiditySource})'
        return rtn

## Implement the Pressure NMEA2000 message
#
# The Pressure message can serve a number of purposes, carrying pressure information for a variety of different sensors
# on the ship, including atmospheric and compressed air systems.  The information is, however, always qualified with a
# source designator.  Some filtering of messages might happen at the logger, however, which means that not all pressure
# messages make it to here.
class Pressure(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    ## Initialise the Pressure message
    #
    # This picks out the date and time of message reception (based on the last known good real time estimate), and the
    # pressure source and pressure as (u16, double, u8, double) for 19B total.  Pressure source is a mapped enum (see
    # Wiki for details); pressure is in Pascals.
    #
    # \param self   Pointer to the object
    # \param buffer Bytes object from which to unpack the information
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed_time, talker_id, pressureSource, pressure) = struct.unpack('<QBBd', buffer)
        self.talker_id = talker_id
        ## Source of pressure measurement (e.g., atmospheric, compressed air)
        self.pressureSource = pressureSource
        ## Pressure, Pascals
        self.pressure = pressure
        super().__init__(elapsed_time)
    
    def payload(self) -> bytes:
        buffer = struct.pack('<QBBd', self.elapsed, self.talker_id, self.pressureSource, self.pressure)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.Pressure.value

    ## Generate a synthetic packet from keyword descriptions
    #
    # This generates a synetic packet from keywords.  Expected keywords are:
    #   'elapsed': Elapsed time (ms) since logger boot
    #   'date':         Real-world date associated with the data
    #   'timestamp':    Real-world time associated with the data
    #   'talker_id':    Talker ID number for the message (as if on a NMEA2000 bus)
    #   'pressure':     Pressure in Pascals
    #   'press_source': Source of pressure (see Wiki for details)
    def data_constructor(self, **kwargs):
        try:
            self.talker_id = kwargs['talker_id']
            self.pressureSource = kwargs['press_source']
            self.pressure = kwargs['pressure']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e
    
    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self) -> str:
        return 'Pressure'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' talker: {self.talker_id}, {self.name()}: pressure = {pressure_to_mbar(self.pressure)} mBar (source {self.pressureSource})'
        return rtn

## Implement the NMEA0183 serial data message
#
# As an extension, the logger can (if the hardware is populated) record data from two separate RS-422 NMEA0183
# data streams, and timestamp in the same manner as the rest of the data.  The code encapsulates the entire message
# in this packet, rather than trying to have a separate packet for each data string type (at least for now).
class SerialString(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        string_length = len(buffer) - 9 # 8B (elapsed time uint64_t) + 1B (channel number)
        (elapsed_time, channel, data) = struct.unpack(f'<QB{string_length}s', buffer)
        ## Serial data encapsulated in the packet
        self.channel = channel
        self.data = data
        super().__init__(elapsed_time)

    def payload(self) -> bytes:
        data_len = len(self.data)
        buffer = struct.pack(f'<QB{data_len}s', self.elapsed, self.channel, self.data)
        return buffer

    def id(self) -> int:
        return PacketTypes.SerialString.value

    ## Generate a synthetic packet from keyword specification
    #
    # This generates a synthetic packet from keywords.  Expected keywords are:
    #   'elapsed': Elapsed time (pseudo-µs) since logger boot
    #   'channel': Channel number associated with the sentence (uint8_t)
    #   'payload': A NMEA0183-formatted sentence, complete with leading '$' and tailing CRC
    def data_constructor(self, **kwargs) -> None:
        try:
            self.channel = kwargs['channel']
            self.data = kwargs['payload']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self):
        return 'SerialString'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' {self.name()}: channel = {self.channel}, payload = |{self.data}|'
        return rtn


##  Unpack the serialiser version information packet, and store versions
#
# This picks apart the information on the version of the serialiser used to generate the file being read.  This should
# always be the first packet in the file, and allows the code to adjust readers if necessary in order to read what's
# coming next.
class SerialiserVersion(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (major, minor, elapsed) = struct.unpack_from('<HHQ', buffer, base)
        base += 12
        (n2000_major, n2000_minor, n2000_patch, n0183_major, n0183_minor, n0183_patch, imu_major, imu_minor, imu_patch, gnss_major, gnss_minor, gnss_patch) = \
                struct.unpack_from('<HHHHHHHHHHHH', buffer, base)
        ## Major software version for the serialiser code
        self.major = major
        ## Minor software version for the serialiser code
        self.minor = minor
        ## A tuple of the NMEA2000 software version
        self.nmea2000 = (n2000_major, n2000_minor, n2000_patch)
        ## A tuple of the NMEA0183 software version
        self.nmea0183 = (n0183_major, n0183_minor, n0183_patch)
        ## A tuple of the IMU software version
        self.imu = (imu_major, imu_minor, imu_patch)
        ### A tuple of the GNSS software version
        self.gnss = (gnss_major, gnss_minor, gnss_patch)
        ## NMEA2000 software version information
        self.nmea2000_version = f'{n2000_major}.{n2000_minor}.{n2000_patch}'
        ## NMEA0183 software version information
        self.nmea0183_version = f'{n0183_major}.{n0183_minor}.{n0183_patch}'
        ## IMU software version information
        self.imu_version = f'{imu_major}.{imu_minor}.{imu_patch}'
        ## GNSS software version information
        self.gnss_version = f'{gnss_major}.{gnss_minor}.{gnss_patch}'

        super().__init__(elapsed)

    def payload(self) -> bytes:
        buffer = struct.pack('<QHHHHHHHHHHHHHH', self.elapsed, self.major, self.minor,
                             self.nmea2000[0], self.nmea2000[1], self.nmea2000[2],
                             self.nmea0183[0], self.nmea0183[1], self.nmea0183[2],
                             self.imu[0], self.imu[1], self.imu[2],
                             self.gnss[0], self.gnss[1], self.gnss[2])
        return buffer
    
    def id(self) -> int:
        return PacketTypes.SerialiserVersion.value
    
    ## Generate a synthetic packet from a keyword specification
    #
    # This generates the packet based on keywords from the call.  Expected keywords are:
    #   'major':    Major version of the serialiser (i.e., what's generating the data)
    #   'minor':    Minor version of the serialiser
    #   'n2000':    3-tuple (major, minor, patch) for the NMEA2000 receiver
    #   'n0183':    3-tuple (major, minor, patch) for the NMEA0183 receiver
    #   'imu':      3-tuple (major, minor, patch) for the IMU receiver
    def data_constructor(self, **kwargs) -> None:
        try:
            self.major = kwargs['major']
            self.minor = kwargs['minor']
            self.nmea2000 = kwargs['n2000']
            self.nmea0183 = kwargs['n0183']
            self.imu = kwargs['imu']
            self.gnss = kwargs['gnss']
            self.nmea2000_version = f'{self.nmea2000[0]}.{self.nmea2000[1]}.{self.nmea2000[2]}'
            self.nmea0183_version = f'{self.nmea0183[0]}.{self.nmea0183[1]}.{self.nmea0183[2]}'
            self.imu_version = f'{self.imu[0]}.{self.imu[1]}.{self.imu[2]}'
            self.gnss_version = f'{self.gnss[0]}.{self.gnss[1]}.{self.gnss[2]}'
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self):
        return 'SerialiserVersion'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' {self.name()}: version = {self.major}.{self.minor}, with NMEA2000 version {self.nmea2000}, NMEA0183 version {self.nmea0183}, IMU version {self.imu}, and GNSS version {self.gnss}'
        return rtn

## Implement the motion sensor data packet
#
# This picks out the information from the on-board motion sensor (if available).  This data is not processed
# (e.g., with a Kalman filter) and may need further work before being useful.
class Motion(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    ## Construct a version of the packet from serialised binary data
    #
    # The buffer should contain 28 bytes for 3-axis acceleration, 3-axis gyro, and internal sensor temperature.
    #
    # \param self   Reference for the object
    # \param buffer A bytes object for the previously serialised packet
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed, ax, ay, az, gx, gy, gz, temp) = struct.unpack('<Qfffffff', buffer)
        ## The acceleration vector, 3D
        self.accel = (ax, ay, az)
        ## The gyroscope rate vector, 3D
        self.gyro = (gx, gy, gz)
        # Die temperature of the motion sensor
        self.temp = temp
        super().__init__(elapsed)

    def payload(self) -> bytes:
        buffer = struct.pack('<Qfffffff', self.elapsed, self.accel[0], self.accel[1], self.accel[2], self.gyro[0], self.gyro[1], self.gyro[2], self.temp)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.Motion.value

    ## Generate an example of the packet from keyword specifications.
    #
    # This generates a synthetic packet based on keyword descriptions.  Expected keywords are:
    #   'elapsed': Elapsed time (ms) since logger boot
    #   'accel':        3-tuple of accelerations (x,y,z)
    #   'gyro':         3-tuple of gyro rates (x,y,z)
    #   'temp':         Scalar temperature
    def data_constructor(self, **kwargs) -> None:
        try:
            self.accel = kwargs['accel']
            self.gyro = kwargs['gyro']
            self.temp = kwargs['temp']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Provide the fixed-text string name for this data pakcet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self):
        return 'Motion'
    
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface.
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = super().__str__() + f' {self.name()}: acc = {self.accel}, gyro = {self.gyro}, temp = {self.temp}'
        return rtn

## Implement the basic metadata packet
#
# This picks out the information from the metadata packet, which gives identification
# information for the logger that created the file. Note that this is not the same as the
# JSONMetadata packet, which provides more detailled information for the post-processing code
# to generate/modify IHO B.12 style GeoJSON metadata.
class Metadata(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (elapsed, id_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        unique_id, = struct.unpack_from(f'<{id_len}s', buffer, base)
        base += id_len
        name_len, = struct.unpack_from('<I', buffer, base)
        base += 4
        name, = struct.unpack_from(f'<{name_len}s', buffer, base)
        self.logger_name = unique_id.decode('UTF-8')
        self.ship_name = name.decode('UTF-8')
        super().__init__(elapsed)

    def payload(self) -> bytes:
        logger_name_len = len(self.logger_name)
        ship_name_len = len(self.ship_name)
        buffer = struct.pack(f'<QI{logger_name_len}sI{ship_name_len}s',
                             self.elapsed,
                             logger_name_len, self.logger_name.encode('UTF-8'),
                             ship_name_len, self.ship_name.encode('UTF-8'))
        return buffer
    
    def id(self) -> int:
        return PacketTypes.Metadata.value

    ## Implement a version of the packet from keywords
    #
    # This generates a synthetic packet based on keyword specifications.  Expected keywords are:
    #   'logger':   String containing the logger's unique identifier (typically a DCDB provider ID and a UUID)
    #   'shipname': String containing some human-readable description of the host platform, often a ship name.
    def data_constructor(self, **kwargs) -> None:
        try:
            self.logger_name = kwargs['logger']
            self.ship_name = kwargs['shipname']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    
    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self):
        return 'Metadata'
    
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface
    #
    # \param self   Pointer to the object
    # \return String representation of the object
    def __str__(self):
        rtn = BaseDataPacket.__str__(self) + f' {self.name()}: logger name (unique ID) = {self.logger_name}, shipname = {self.ship_name}'
        return rtn

## Implement the algorithm packet
#
# This picks out the information from the algorithm request packet, which provides an algorithm name
# and parameter set that the logger would recommend running on the data in the cloud, if available
class AlgorithmRequest(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (elapsed, algname_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        algname, = struct.unpack_from(f'<{algname_len}s', buffer, base)
        base += algname_len
        param_len, = struct.unpack_from('<I', buffer, base)
        base += 4
        algparams, = struct.unpack_from(f'<{param_len}s', buffer, base)
        self.algorithm = algname
        self.parameters = algparams
        super().__init__(elapsed)
    
    def payload(self) -> bytes:
        name_len = len(self.algorithm)
        param_len = len(self.parameters)
        buffer = struct.pack(f'<QI{name_len}sI{param_len}s',
                             self.elapsed,
                             name_len, self.algorithm,
                             param_len, self.parameters)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.AlgorithmRequest.value

    def data_constructor(self, **kwargs) -> None:
        try:
            self.algorithm = kwargs['name'].encode('UTF-8')
            self.parameters = kwargs['params'].encode('UTF-8')
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e
    
    ## Provide the fixed-text string name for this data packet
    #
    # This simply report the human-readable name for the class so that reporting is possible
    #
    # \param self   Pointer to the object
    # \return String with the human-readable name of the packet
    def name(self):
        return 'AlgorithmRequest'
        
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data pacet for the standard streaming output interface
    #
    # \param self   Pointer to the object
    # \return String representation of the obect
    def __str__(self):
        rtn = BaseDataPacket.__str__(self) + f' {self.name()}: algorithm = {self.algorithm}, parameters = {self.parameters}'
        return rtn

## Implement the JSON metadata packet
#
# This picks out information on metadata elements that the logger would like to send into the JSON
# file being constructed for each data file being transmitted to the database.  This is provided by
# the user and cached on the logger, and then transmitted as is, without interpretation.
class JSONMetadata(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (elapsed, meta_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        meta, = struct.unpack_from(f'<{meta_len}s', buffer, base)
        self.metadata_element = meta
        super().__init__(elapsed)

    def payload(self) -> bytes:
        meta_len = len(self.metadata_element)
        buffer = struct.pack(f'<QI{meta_len}s', self.elapsed, meta_len, self.metadata_element)
        return buffer
    
    def id(self) -> int:
        return PacketTypes.JSONMetadata.value

    ## Construct the packet representation from keywords
    #
    # This constructs a representation of the packet from keywords.  Expected keywords are:
    #   'meta': String representation of a JSON-style dictionary containing any (IHO B.12 style) metadata
    #
    # Although the Python implementation doesn't mind, the logger implementation of the serialiser
    # requires that there be no CR/LF in the string; readers of the packet might have the same assumption.
    def data_constructor(self, **kwargs) -> None:
        try:
            if type(kwargs['meta']) != 'bytes':
                self.metadata_element = kwargs['meta'].encode('UTF-8')
            else:
                self.metadata_element = kwargs['meta']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e
        
    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    def name(self):
        return 'JSONMetadata'
    
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for the standard streaming output interface
    #
    # \param self
    # \return String representation of the object
    def __str__(self):
        rtn = BaseDataPacket.__str__(self) + f' {self.name()}: metadata element = |{self.metadata_element.decode("UTF-8")}|'
        return rtn

## Implement a packet to hold information on NMEA0183 packets being recorded
#
# The logger has the ability to filter the NMEA0183 sentences that are received so that it only  records to
# SD card those that are of interest.  Getting the filtering right can be important to let the capture run
# for as long as possible. 
class NMEA0183Filter(BaseDataPacket):
    ## Initialise the object using the supplied buffer of data, or keywords if appropriate
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Initialise the packet from a binary buffer
    #
    # This takes the binary buffer presented and unpacks into an instance of the packet.
    #
    # \param self   Reference for the object
    # \param buffer Binary buffer with serialised information for the packet
    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (elapsed, id_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        recog_string, = struct.unpack_from(f'<{id_len}s', buffer, base)
        self.recog_string = recog_string
        super().__init__(elapsed)
    
    ## Initialise the packet from keyword arguments
    #
    # This takes the keywords provided and attempts to initialise the packet.  For this packet, valid
    # keywords are:
    #   'sentence': String containing the three-letter sentence name(s) to be accepted for recording
    #
    # Note that you have to have comma-separated sentence names if more than one is provided.
    #
    # \param self       Reference for the object
    # \param **kwargs   Keyword dictionary with parameters for the packet
    def data_constructor(self, **kwargs) -> None:
        try:
            self.recog_string = kwargs['sentence'].encode('UTF-8')
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e
    
    ## Encode the current packet for serialisation
    #
    # From the parameters set in the packet, convert to a stream of bytes that can be used to serialise
    # the packet to an output stream.  Note that this returns only the contents of the packet; the
    # packet length, recognition ID, etc., must be added separately.
    #
    # \param self   Reference for the object
    # \return Bytes array with the binary representation of the packet-specific parameters
    def payload(self) -> bytes:
        recog_len = len(self.recog_string)
        buffer = struct.pack(f'<QI{recog_len}s', self.elapsed, recog_len, self.recog_string)
        return buffer
    
    ## Provide the recognition ID for the packet, as used in the binary file
    #
    # Each packet has a reference number that's used as an ID; this routine provides that number
    #
    # \param self   Reference for the object
    # \returns Integer identification number for the packet
    def id(self) ->int:
        return PacketTypes.NMEA0183Filter.value

    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Reference for the object
    # \return String with th ename of the object
    def name(self) -> str:
        return 'NMEA0183Filter'

    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for standard streaming output interface
    #
    # \param self   Reference for the object
    # \return String representation of the object
    def __str__(self) -> str:
        rtn = BaseDataPacket.__str__(self) + f' {self.name()}: sentence recognition string = |{self.recog_string.decode("UTF-8")}|'
        return rtn

## Implement a packet to store a JSON description of the sensor scales used by on-board sensors
#
# The WIBL logger has at least an on-board IMU, which generates integer readings for the accelerations
# and gyro rates; these need to be converted by known scale factors (depending on the maximum range
# configured) to give SI units (m/s and rad/s).  This packet contains a JSON-format string to provide
# these scales.  Of course, since it's just a JSON string, it can also be readily extended for other
# sensors that might be embedded in other implementations.
class SensorScales(BaseDataPacket):
    ## Initialise the packet using either a bytes buffer from a file, or keywords ab initio
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data 
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Construct for a serialised buffer of bytes
    #
    # This attempts to construct the packet from a previously serialised version, typically from a WIBL
    # logger.  The serialisation assumes a length word followed by a serialised JSON dictionary as a
    # simple C-style string.
    #
    # \param self   Reference for the object
    # \param buffer Binary buffer with serialised information for the packet
    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (elapsed, config_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        convert_string = f'<{config_len}s'
        config, = struct.unpack_from(convert_string, buffer, base)
        self.config = json.loads(config)
        super().__init__(elapsed)

    ## Initialise the packet from keyword arguments
    #
    # This takes the keywords provided and attempts to initialise the packet.  For this packet, valid
    # keywords are:
    #   'scales': Dict containing the parameters scales required for the packet
    #
    # \param self       Reference for the object
    # \param **kwargs   Keyword dictionary with parameters for the packet
    def data_constructor(self, **kwargs) -> None:
        try:
            if type(kwargs['scales']) != 'Dict':
                if type(kwargs['scales']) == 'bytes':
                    self.config = json.loads(kwargs['scales'].decode('UTF-8'))
                else:
                    self.config = json.load(kwargs['scales'])
            else:
                self.config = kwargs['scales']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Encode the current packet for serialisation
    #
    # From the parameters set in the packet, convert to a stream of bytes that can be used to serialise
    # the packet to an output stream.  Note that this returns only the contents of the packet; the
    # packet length, recognition ID, etc., must be added separately.
    #
    # \param self   Reference for the object
    # \return Bytes array with the binary representation of the packet-specific parameters
    def payload(self) -> bytes:
        config = json.dumps(self.config, separators=(',', ':')).encode('UTF-8')
        config_len = len(config)
        buffer = struct.pack(f'<QI{config_len}s', self.elapsed, config_len, config)
        return buffer

    ## Provide the recognition ID for the packet, as used in the binary file
    #
    # Each packet has a reference number that's used as an ID; this routine provides that number
    #
    # \param self   Reference for the object
    # \returns Integer identification number for the packet
    def id(self) -> int:
        return PacketTypes.SensorScales.value
    
    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Reference for the object
    # \return String with th ename of the object
    def name(self) -> str:
        return 'SensorScales'
    
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for standard streaming output interface
    #
    # \param self   Reference for the object
    # \return String representation of the object
    def __str__(self) -> str:
        rtn = BaseDataPacket.__str__(self) + f' {self.name()}: sensor scales =|{self.config}|'
        return rtn

## Implement a packet to hold IMU information from a WIBL logger
#
# The IMU on the standard WIBL logger is a 6-dof device, and therefore provides a 3-axis acceleration and 3-axis
# gyro rate estimate.  The particular device used also provides a die temperature estimate (needed to calibrate
# internally) which is also serialised.
class RawIMU(BaseDataPacket):
    ## Initialise the packet using either a bytes buffer from a file, or keywords ab initio
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data 
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Construct for a serialised buffer of bytes
    #
    # This attempts to construct the packet from a previously serialised version, typically from a WIBL
    # logger.  The serialisation assumes a length word followed by a serialised JSON dictionary as a
    # simple C-style string.
    #
    # \param self   Reference for the object
    # \param buffer Binary buffer with serialised information for the packet
    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed, t, gx, gy, gz, ax, ay, az) = struct.unpack('<Qhhhhhhh', buffer)
        self.accel = (ax, ay, az)
        self.gyro = (gx, gy, gz)
        self.temp = t
        super().__init__(elapsed)

    ## Initialise the packet from keyword arguments
    #
    # This takes the keywords provided and attempts to initialise the packet.  For this packet, valid
    # keywords are:
    #   'accel': 3-tuple of int16s for accelerations (using appropriate scale factors)
    #   'gyro': 3-tuple of int16s for gyro rates (using appropriate scale factors)
    #   'temp': int16 for temperature (using appropriate scale factors)
    #   'elapsed': uint32 for elapsed time of the packet
    #
    # \param self       Reference for the object
    # \param **kwargs   Keyword dictionary with parameters for the packet
    def data_constructor(self, **kwargs) -> None:
        try:
            self.accel = kwargs['accel']
            self.gyro = kwargs['gyro']
            self.temp = kwargs['temp']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Encode the current packet for serialisation
    #
    # From the parameters set in the packet, convert to a stream of bytes that can be used to serialise
    # the packet to an output stream.  Note that this returns only the contents of the packet; the
    # packet length, recognition ID, etc., must be added separately.
    #
    # \param self   Reference for the object
    # \return Bytes array with the binary representation of the packet-specific parameters
    def payload(self) -> bytes:
        buffer = struct.pack('<Qhhhhhhh', self.elapsed, self.temp, self.gyro[0], self.gyro[1], self.gyro[2], self.accel[0], self.accel[1], self.accel[2])
        return buffer

    ## Provide the recognition ID for the packet, as used in the binary file
    #
    # Each packet has a reference number that's used as an ID; this routine provides that number
    #
    # \param self   Reference for the object
    # \returns Integer identification number for the packet
    def id(self) -> int:
        return PacketTypes.RawIMU.value
    
    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Reference for the object
    # \return String with th ename of the object
    def name(self) -> str:
        return 'RawIMU'
    
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for standard streaming output interface
    #
    # \param self   Reference for the object
    # \return String representation of the object
    def __str__(self) -> str:
        rtn = super().__str__() + f' {self.name()}: acc = {self.accel}, gyro = {self.gyro}, temp = {self.temp}'
        return rtn

## Implement a packet to store the configuration specification for a logger
#
# The WIBL logger can serialise a JSON-formatted dictionary containing all of the configuration parameters for
# the current setup of the logger.  This packet encapsulates that string so that it can be used to determine the
# configuration during processing, if required (or for general monitoring, etc.)
class Setup(BaseDataPacket):
    ## Initialise the packet using either a bytes buffer from a file, or keywords ab initio
    #
    # If the keywords include "buffer", the code assumes that the contents of the buffer are a serialised
    # version of the packet, and attempts to unpack it.  Otherwise, the code assumes that the keywords contain
    # information required to initialise the packet, and attempts to pull them from the dictionary.
    #
    # \param self   Reference for the object
    # \param kwargs Named arguments to initialise parameters, or "buffer" to unpack from binary data 
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)
    
    ## Construct for a serialised buffer of bytes
    #
    # This attempts to construct the packet from a previously serialised version, typically from a WIBL
    # logger.  The serialisation assumes a length word followed by a serialised JSON dictionary as a
    # simple C-style string.
    #
    # \param self   Reference for the object
    # \param buffer Binary buffer with serialised information for the packet
    def buffer_constructor(self, buffer: bytes) -> None:
        base = 0
        (elapsed, setup_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        convert_string = f'<{setup_len}s'
        setup, = struct.unpack_from(convert_string, buffer, base)
        self.setup = json.loads(setup)
        super().__init__(elapsed)

    ## Initialise the packet from keyword arguments
    #
    # This takes the keywords provided and attempts to initialise the packet.  The JSON-serialisable
    # dictionary must contain at least { 'version': { 'commandproc': 'M.m.p' }} to be recognised by
    # the logger, which is validated before the packet is constructed.
    # For this packet, valid keywords are:
    #   'setup':    Dict containing JSON-serialisable configuration information, or a bytes array or string
    #               containing JSON-serialised dictionary information that can be reconstructed.
    #
    # \param self       Reference for the object
    # \param **kwargs   Keyword dictionary with parameters for the packet
    def data_constructor(self, **kwargs) -> None:
        try:
            if type(kwargs['setup']) != 'Dict':
                if type(kwargs['setup']) == 'bytes':
                    self.setup = json.loads(kwargs['setup'].decode('UTF-8'))
                else:
                    self.setup = json.load(kwargs['setup'])
            else:
                self.setup = kwargs['setup']
            if 'version' not in self.setup or 'commandproc' not in self.setup['version']:
                raise SpecificationError('JSON specification does not contain version information.')
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    ## Encode the current packet for serialisation
    #
    # From the parameters set in the packet, convert to a stream of bytes that can be used to serialise
    # the packet to an output stream.  Note that this returns only the contents of the packet; the
    # packet length, recognition ID, etc., must be added separately.
    #
    # \param self   Reference for the object
    # \return Bytes array with the binary representation of the packet-specific parameters
    def payload(self) -> bytes:
        stringified = json.dumps(self.setup).encode('UTF-8')
        stringified_len = len(stringified)
        buffer = struct.pack(f'<QI{stringified_len}s', self.elapsed, stringified_len, stringified)
        return buffer

    ## Provide the recognition ID for the packet, as used in the binary file
    #
    # Each packet has a reference number that's used as an ID; this routine provides that number
    #
    # \param self   Reference for the object
    # \returns Integer identification number for the packet
    def id(self) -> int:
        return PacketTypes.Setup.value
    
    ## Provide the fixed-text string name for this data packet
    #
    # This simply reports the human-readable name for the class so that reporting is possible
    #
    # \param self   Reference for the object
    # \return String with the name of the object
    def name(self) -> str:
        return 'Setup'
    
    ## Implement the printable interface for this class, allowing it to be streamed
    #
    # This converts to human-readable version of the data packet for standard streaming output interface
    #
    # \param self   Reference for the object
    # \return String representation of the object
    def __str__(self) -> str:
        rtn = super().__str__() + f' {self.name()}: json = |{self.setup}|'
        return rtn

## Implement a packet to store the configuration of which PGNs to record as binary data
#
# The WIBL logger can serialise binary NMEA2000 packets to a hold-all packet (\a MNEA2000Binary), so
# that packets of interest that are not immediately required for the core depth logger can be stored for
# future use.  This packet holds the JSON string that specifies which PGNs to record in this fashion (in
# addition to the core set that are always recorded).
class NMEA2000PGNs(BaseDataPacket):
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base: int = 0
        (elapsed, setup_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        convert_string = f'<{setup_len}s'
        config, = struct.unpack_from(convert_string, buffer, base)
        self.config = json.loads(config)
        super().__init__(elapsed)

    def data_constructor(self, **kwargs) -> None:
        try:
            if type(kwargs['config']) != 'Dict':
                if type(kwargs['config']) == 'bytes':
                    self.config = json.loads(kwargs['config'].decode('UTF-8'))
                else:
                    self.config = json.loads(kwargs['config'])
            else:
                self.config = kwargs['config']
            if 'count' not in self.config or 'ids' not in self.config:
                raise SpecificationError('PGN configuration does not contain count or id information')
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    def payload(self) -> bytes:
        stringified = json.dumps(self.config).encode('UTF-8')
        stringified_len = len(stringified)
        buffer = struct.pack(f'<QI{stringified_len}s', self.elapsed, stringified_len, stringified)
        return buffer

    def id(self) -> int:
        return PacketTypes.NMEA2000PGNs.value

    def name(self) -> str:
        return 'PGNs'

    def __str__(self) -> str:
        rtn = super().__str__() + f' {self.name()}: json = |{self.config}|'
        return rtn

class NMEA2000Binary(BaseDataPacket):
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base: int = 0
        (elapsed_time, pgn, buf_len) = struct.unpack_from('<QII', buffer, base)
        base += 16
        self.pgn = pgn
        convert_string = f'<{buf_len}s'
        buf, = struct.unpack_from(convert_string, buffer, base)
        self.raw = buf
        super().__init__(elapsed_time)

    def data_constructor(self, **kwargs) -> None:
        try:
            self.pgn = kwargs['pgn']
            self.raw = kwargs['raw']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    def payload(self) -> bytes:
        raw_len: int = len(self.raw)
        buffer = struct.pack(f'<QII{raw_len}s', self.elapsed, self.pgn, raw_len, self.raw)
        return buffer

    def id(self) -> int:
        return PacketTypes.NMEA2000Binary.value

    def name(self) -> str:
        return 'N2KBinary'

    def __str__(self) -> str:
        rtn = super().__str__() + f' {self.name()}: PGN {self.pgn} = {self.raw}'
        return rtn

class GNSSBinary(BaseDataPacket):
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        base: int = 0
        (elapsed, buf_len) = struct.unpack_from('<QI', buffer, base)
        base += 12
        convert_string = f'<{buf_len}s'
        buf, = struct.unpack_from(convert_string, buffer, base)
        self.raw = buf
        super().__init__(elapsed)

    def data_constructor(self, **kwargs) -> None:
        try:
            self.raw = kwargs['raw']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    def payload(self) -> bytes:
        raw_len: int = len(self.raw)
        buffer = struct.pack(f'<QI{raw_len}s', self.elapsed, raw_len, self.raw)
        return buffer

    def id(self) -> int:
        return PacketTypes.GNSSBinary.value

    def name(self) -> str:
        return 'GNSSBinary'

    def __str__(self) -> str:
        rtn = super().__str__() + f' {self.name()}: {self.raw}'
        return rtn

class GNSS1PPS(BaseDataPacket):
    def __init__(self, **kwargs):
        if 'buffer' in kwargs:
            self.buffer_constructor(kwargs['buffer'])
        else:
            self.data_constructor(**kwargs)

    def buffer_constructor(self, buffer: bytes) -> None:
        (elapsed, utc_second, utc_microsecond) = struct.unpack_from('<QII', buffer)
        self.utc_second = utc_second
        self.utc_microsecond = utc_microsecond
        super().__init__(elapsed)

    def data_constructor(self, **kwargs) -> None:
        try:
            self.utc_second = kwargs['utc_second']
            self.utc_microsecond = kwargs['utc_microsecond']
            super().__init__(kwargs['elapsed'])
        except KeyError as e:
            raise SpecificationError('Bad packet parameters') from e

    def payload(self) -> bytes:
        buffer = struct.pack('<QII', self.elapsed, self.utc_second, self.utc_microsecond)
        return buffer

    def id(self) -> int:
        return PacketTypes.GNSS1PPS.value

    def name(self) -> str:
        return 'GNSS1PPS'

    def __str__(self) -> str:
        rtn = super().__str__() + f' {self.name()}: {self.utc_second} s + {self.utc_microsecond} µs since 1970-01-01/00:00:00 UTC'
        return rtn

## Translate packets out of the binary file, reconstituing as an appropriate class
#
# This provides the primary interface for the user to the binary data generated by the logger.  Calling the next_packet
# method pulls the next packet header, checks for type and size, and then reads the following byte sequence to the
# required length before translating to an instantiation of the appropriate class.  Unknown packets generate a warning.
class PacketFactory(PacketFactoryBase):
    version_major = WIBL_FILE_VERSION_MAJOR
    version_minor = WIBL_FILE_VERSION_MINOR

    SerialiserVersion = SerialiserVersion
    SystemTime = SystemTime
    Attitude = Attitude
    Depth = Depth
    COG = COG
    GNSS = GNSS
    Environment = Environment
    Temperature = Temperature
    Humidity = Humidity
    Pressure = Pressure
    SerialString = SerialString
    Motion = Motion
    Metadata = Metadata
    AlgorithmRequest = AlgorithmRequest
    JSONMetadata = JSONMetadata
    NMEA0183Filter = NMEA0183Filter
    SensorScales = SensorScales
    RawIMU = RawIMU
    Setup = Setup
    NMEA2000PGNs = NMEA2000PGNs
    NMEA2000Binary = NMEA2000Binary
    GNSSBinary = GNSSBinary
    GNSS1PPS = GNSS1PPS

    def _generate_packet(self, pkt_id: int, buffer: bytes, last_pos: int) -> BaseDataPacket | None:
        rtn = None
        try:
            if pkt_id == PacketTypes.SerialiserVersion.value:
                rtn = SerialiserVersion(buffer=buffer)
            elif pkt_id == PacketTypes.SystemTime.value:
                rtn = SystemTime(buffer=buffer)
            elif pkt_id == PacketTypes.Attitude.value:
                rtn = Attitude(buffer=buffer)
            elif pkt_id == PacketTypes.Depth.value:
                rtn = Depth(buffer=buffer)
            elif pkt_id == PacketTypes.COG.value:
                rtn = COG(buffer=buffer)
            elif pkt_id == PacketTypes.GNSS.value:
                rtn = GNSS(buffer=buffer)
            elif pkt_id == PacketTypes.Environment.value:
                rtn = Environment(buffer=buffer)
            elif pkt_id == PacketTypes.Temperature.value:
                rtn = Temperature(buffer=buffer)
            elif pkt_id == PacketTypes.Humidity.value:
                rtn = Humidity(buffer=buffer)
            elif pkt_id == PacketTypes.Pressure.value:
                rtn = Pressure(buffer=buffer)
            elif pkt_id == PacketTypes.SerialString.value:
                rtn = SerialString(buffer=buffer)
            elif pkt_id == PacketTypes.Motion.value:
                rtn = Motion(buffer=buffer)
            elif pkt_id == PacketTypes.Metadata.value:
                rtn = Metadata(buffer=buffer)
            elif pkt_id == PacketTypes.AlgorithmRequest.value:
                rtn = AlgorithmRequest(buffer=buffer)
            elif pkt_id == PacketTypes.JSONMetadata.value:
                rtn = JSONMetadata(buffer=buffer)
            elif pkt_id == PacketTypes.NMEA0183Filter.value:
                rtn = NMEA0183Filter(buffer=buffer)
            elif pkt_id == PacketTypes.SensorScales.value:
                rtn = SensorScales(buffer=buffer)
            elif pkt_id == PacketTypes.RawIMU.value:
                rtn = RawIMU(buffer=buffer)
            elif pkt_id == PacketTypes.Setup.value:
                rtn = Setup(buffer=buffer)
            elif pkt_id == PacketTypes.NMEA2000PGNs.value:
                rtn = NMEA2000PGNs(buffer=buffer)
            elif pkt_id == PacketTypes.NMEA2000Binary.value:
                rtn = NMEA2000Binary(buffer=buffer)
            elif pkt_id == PacketTypes.GNSSBinary.value:
                rtn = GNSSBinary(buffer=buffer)
            elif pkt_id == PacketTypes.GNSS1PPS.value:
                rtn = GNSS1PPS(buffer=buffer)
            else:
                print(f"Unknown packet number {self.packets_read} with ID {pkt_id} and name "
                      f"'{PacketTypes(pkt_id).name}' in input stream; ignored.")
                rtn = None
        except struct.error as e:
            if self.strict_mode:
                raise PacketTranscriptionError(str(e))
            else:
                print(f"WARNING: Unable to read packet number {self.packets_read} with ID {pkt_id} and name "
                      f"'{PacketTypes(pkt_id).name}' at byte offset {last_pos} of file '{self.file.name}' "
                      f"due to error: '{str(e)}'. Ignoring as strict_mode is False.")

        return rtn

class LoggerFile(LoggerFileBase):
    version_major = WIBL_FILE_VERSION_MAJOR
    version_minor = WIBL_FILE_VERSION_MINOR
    packet_factory = PacketFactory
