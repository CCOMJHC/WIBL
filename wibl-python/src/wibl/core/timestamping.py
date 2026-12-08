##\file Timestamping.py
# \brief Read a binary data file from the WIBL data logger, and generate timestamped data
#
# The WIBL data logger reports, for each packet received, the elapsed time with respect
# to the logger's time ticker, and the data.  Although the code estimates a UTC "current" time from
# the information from NMEA networks or (by preference) the GNSS module, this is necessarily causal and
# therefore is only used for simple things like time-stamping the raw data file creation date, and isn't
# preserved in the raw output file.  This code is therefore designed to read through the raw file and
# extract anything that can be used to reference the time (1PPS packets from the GNSS module, SystemTime
# or -- in extremis -- GNSS from NMEA2000, and ZDA/RMC from NMEA0183), and making a correspondence table
# between the elapsed time associated with that packet and the noted UTC time.  This table is then used
# to generate UTC timestamps for the depths being output by interpolating their elapsed time to a UTC
# timestamp.
#    The code is pretty simple, just doing linear interpolation between timestamps of the reference
# time in order to generate the real-world times.
#
# Copyright 2026 Center for Coastal and Ocean Mapping & NOAA-UNH Joint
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

from typing import Any
import datetime as dt
import pynmea2 as nmea

from wibl import __version__ as proc_version
from wibl.core.fileloader import load_file
from wibl.core.logger_file.base import DataPacket
from wibl.core.source_selector import SourceDescriptor, extract_packet_descriptor
from wibl.core.algorithm import AlgorithmPhase, UnknownAlgorithm
from wibl.core.algorithm.runner import run_algorithms
from wibl.core import Lineage
from wibl.core.interpolation import InterpTable
from wibl.core.statistics import PktStats, PktFaults


## Exception to indicate that there is no data to interpolate from the WIBL file
class NoData(Exception):
    pass

## Exception to indicate that the file does not contain viable time, depth, and position sources
class NotViable(Exception):
    pass

## Exception to indicate that the WIBL file is newer than the latest version understood by the code
class NewerDataFile(Exception):
    pass

## Exception to indicate that no time source was foundß
class NoTimeSource(Exception):
    pass

## Construct an encoded integer representing a protocol version
#
# Create an encoded integer that represents a combined major/minor version
# number for a protocol.  This allows for simple integer comparison to determine
# newer/earlier/equivalent versions.
#
# \param major  Major version for the protocol implementation
# \param minor  Minor version for the protocol implementation
# \return Encoded integer for protocol version

def protocol_version(major: int, minor: int) -> int:
    """Convert the version information for the serialiser protocol to an integer so that we can do simple
       comparisons against what we find in the file being processed.

        Inputs:
            major   (int) Major verion number for a protocol implementaiton
            minor   (int) Minor version number for a protocol implementation
        Output:
            (int) Combined (encoded) version indicator
    """
    return major * 1000 + minor

# We need to make sure that we aren't asked to process a version of the data format newer than we know
# (although we should accept anything older).  These define the latest version of the protocol that's
# understood by the code.

## Latest major protocol version understood by the code
protocol_version_major = 1
## Latest minor protocol version understood by the code
protocol_version_minor = 5
 
## Maximum protocol version understood by the code
maximum_version = protocol_version(protocol_version_major, protocol_version_minor)

## Parse an NMEA0183 message from a data packet
#
# This function attempts to parse an NMEA0183 message from the given data packet. If parsing fails, it
# records the appropriate fault in the statistics object and returns an empty sentence.
#
# \param pkt      Data packet containing the NMEA0183 message
# \param stats    Packet statistics object for tracking faults
# \param verbose  Enable verbose output for debugging
# \return Parsed NMEA sentence object, or an empty sentence on failure
#
def parse_nmea0183_message(pkt: DataPacket, stats: PktStats, verbose: bool = False) -> nmea.NMEASentence:
    data_bytes: bytes | None = getattr(pkt, 'data')
    if not data_bytes:
        stats.Fault(pkt.name(), PktFaults.ParseFault)
        return nmea.NMEASentence()

    try:
        data = data_bytes.decode('UTF-8')
    except UnicodeDecodeError as e:
        if verbose and stats.FaultCount(pkt.name()) < stats.fault_limit:
            print(f'Error: NMEA0183 Decode error: {e}')
        stats.Fault(pkt.name(), PktFaults.DecodeFault)
        return nmea.NMEASentence()
    
    if len(data) > 11:
        try:
            return nmea.parse(data)
        except nmea.ChecksumError as e:
            if verbose and stats.FaultCount(pkt.name()) < stats.fault_limit:
                print(f'Checksum error: {e}')
            stats.Fault(pkt.name(), PktFaults.ChecksumFault)
        except nmea.ParseError as e:
            if verbose and stats.FaultCount(pkt.name()) < stats.fault_limit:
                print(f'Parse error: {e}')
            stats.Fault(pkt.name(), PktFaults.ParseFault)
        except AttributeError as e:
            if verbose and stats.FaultCount(pkt.name()) < stats.fault_limit:
                print(f'Attribute error: {e}')
            stats.Fault(pkt.name(), PktFaults.AttributeFault)
        except TypeError as e:
            if verbose and stats.FaultCount(pkt.name()) < stats.fault_limit:
                print(f'Type error: {e}')
            stats.Fault(pkt.name(), PktFaults.TypeFault)
    else:
        # Packets have to be at least 11 characters to contain all of the mandatory elements.
        # Usually a short packet is broken in some fashion, and should be ignored.
        if verbose and stats.FaultCount(pkt.name()) < stats.fault_limit:
            print(f'Error: short message: {data}; ignoring.')
        stats.Fault(pkt.name(), PktFaults.ShortMessage)
    return nmea.NMEASentence()

class ElapsedTime:
    def __init__(self, input_limit: int) -> None:
        self.input_limit: int = input_limit
        self.last_elapsed: int = 0
        self.offset: int = 0

    def fixup(self, elapsed: int) -> int:
        if elapsed < self.last_elapsed:
            # Handle wrap-around
            self.offset += self.input_limit
        self.last_elapsed = elapsed
        return elapsed + self.offset

## Construct a dictionary of interpolated observation data from a given WIBL file
#
# This carries out the basic read-convert-preprocess operations for a WIBL binary file, loading in all
# of the packets, fixing up any missing elapsed timestamps on the packets using real-world indicators
# in the packets, and then assigning real-world times to all of the recorded observable data packets,
# interpolating the positioning information at those points to give a (time, position, observation) set
# for each observation data set.  The data are encoded into a dictionary with auxiliary information
# such as metadata identifying the logger, required processing algorithms, etc. If kwarg 'process_algorithms'
# is set to True, execution of any algorithms defined in WIBL file `filename` will be enabled for phases
# `AlgorithmPhase.ON_LOAD` and `AlgorithmPhase.AFTER_TIME_INTERP`.
#
# \param filename               Local filename for the source WIBL file
# \param elapsed_time_quantum   Maximum value that can be represented by the elapsed times in the packets
# \param lineage                `wibl.core.Lineage` instance used to track any processing done on data from `filename`
# \param kwargs                 Keyword dictionary for 'verbose' (bool), 'fault_limit' (int),
#                               'process_algorithms' (bool), 'strict_mode' (bool), and 'bad_talkers' (list[int])
# \return Dictionary mapping identification names for the various datasets to the interpolated data arrays
def time_interpolation(filename: str, lineage: Lineage, elapsed_time_quantum: int, **kwargs) -> dict[str, Any]:
    # Defaults for the control knobs that can be adjusted using the kwargs
    verbose: bool = False           # Report in detail what's going on
    fault_limit: int = 10           # Stop reporting details of errors after this, to avoid spamming the terminal
    process_algorithms: bool = True # Run processing algorithms throughout the read
    strict_mode: bool = False       # Stop if anything goes wrong (i.e., strict checking)
    bad_talkers: list[int] = []     # List of NMEA2000 talkers to ignore (by talker ID number)
    backup_op_spec: dict[str, Any] | None = None  # Optional backup operational specifications

    if 'verbose' in kwargs:
        verbose = kwargs['verbose']
    if 'fault_limit' in kwargs:
        fault_limit = kwargs['fault_limit']
    if 'process_algorithms' in kwargs:
        process_algorithms = kwargs['process_algorithms']
    if 'strict_mode' in kwargs:
        strict_mode = kwargs['strict_mode']
    if 'bad_talkers' in kwargs:
        bad_talkers = kwargs['bad_talkers']
    if 'backup_op_spec' in kwargs:
        backup_op_spec = kwargs['backup_op_spec']
    
    # Pull all of the packets out of the file, and fix up any preliminary problems
    try:
        stats, selected_sources, packets, algorithms = load_file(filename, lineage, verbose, fault_limit,
                                                                 process_algorithms=process_algorithms,
                                                                 strict_mode=strict_mode,
                                                                 bad_talkers=bad_talkers,
                                                                 backup_op_spec=backup_op_spec)
    except UnknownAlgorithm as e:
        if verbose:
            print(f'Unable to load file due to unknown algorithm encountered: {str(e)}')
        raise e
    
    if verbose:
        print(stats)

    if not selected_sources.complete():
        raise NotViable(f"File does not contain viable time, depth, and position sources ({selected_sources}).")

    time_table = InterpTable(['ref',])              # Mapping of elapsed time to real-world time
    position_table = InterpTable(['lon', 'lat'])    # Mapping of elapsed time to position information
    depth_table = InterpTable(['z',])               # Mapping of elapsed time to depth
    hdg_table = InterpTable(['h',])                 # Mapping of elapsed time to heading information
    wattemp_table = InterpTable(['temp',])          # Mapping of elapsed time to water temperature
    wind_table = InterpTable(['dir', 'spd'])        # Mapping of elapsed time to wind direction and speed

    logger_name = None      # Name of the logger (usually the identification)
    platform_name = None    # Name of the platform doing the logging
    metadata = None         # Any JSON metadata string provided in the WIBL file
    logger_version: str = "undefined"

    seconds_per_day = 24.0 * 60.0 * 60.0

    # Depending on the logger, it's possible that the elapsed time counter for the data packet could wrap around
    # at the level given in the \a elapsed_time_quantum.  Depending on how the logger manages multiple input
    # streams, you can't necessarily guarantee that the elapsed time in the file as a whole is monotone increasing
    # (for example, a long NMEA0183 message like GGA might start before a short NMEA2000 packet like SystemTime, and
    # therefore have an earlier elapsed time, but be written into the file later).  Consequently, you need to track
    # the elapsed time for each stream separately: the data stream being selected for each table has to be monotone
    # increasing within the file, since it comes from the same source, and causality is a thing.  Note that this
    # might not be true if you're working with older data files that do not have the talker_id and channel
    # information set (or which come from a logger where that information isn't available), in which case there isn't
    # a great automated solution, since the data source selection might not work well.
    time_elapsed: ElapsedTime = ElapsedTime(elapsed_time_quantum)
    position_elapsed: ElapsedTime = ElapsedTime(elapsed_time_quantum)
    depth_elapsed: ElapsedTime = ElapsedTime(elapsed_time_quantum)
    hdg_elapsed: ElapsedTime = ElapsedTime(elapsed_time_quantum)
    wattemp_elapsed: ElapsedTime = ElapsedTime(elapsed_time_quantum)
    wind_elapsed: ElapsedTime = ElapsedTime(elapsed_time_quantum)

    stats = PktStats(fault_limit) # Reset statistics so that we don't double count on the second pass
    pkt_count: int = 0
    for pkt in packets:
        # There are some informational packets in the file that we can handle even if they
        # don't have assigned elapsed times; we deal with these first so that we can then
        # safely ignore any packets that are not time-enabled.
        pkt_desc: SourceDescriptor = extract_packet_descriptor(pkt)
        if pkt_desc.message is None:
            continue
        stats.Observed(pkt_desc)
        match pkt_desc.message:
            case 'SerialiserVersion':
                major: int|None = pkt.get('major')
                minor: int|None = pkt.get('minor')
                assert(major is not None and minor is not None)
                if protocol_version(major, minor) > maximum_version:
                    raise NewerDataFile(protocol_version(major, minor))
                versions: list[str] = []
                versions.append(f'SER={major}.{minor}')
                versions.append(f'N2K={pkt.get("nmea2000_version")}')
                versions.append(f'N1K={pkt.get("nmea0183_version")}')
                versions.append(f'IMU={pkt.get("imu_version")}')
                gnss_version: str|None = pkt.get('gnss_version')
                if gnss_version:
                    versions.append(f'GNSS={gnss_version}')
                logger_version = '/'.join(versions)
            case 'Metadata':
                logger_name = pkt.get('logger_name')
                platform_name = pkt.get('ship_name')
            case 'JSONMetadata':
                metadata = pkt.get('metadata_element')
                if metadata:
                    metadata = metadata.decode('UTF-8')
        
        # After this point, any packet that we're interested in has to have an elapsed time assigned
        if pkt.elapsedcount() < 0:
            pkt_count += 1
            continue

        assert(selected_sources.time and selected_sources.position and selected_sources.depth)
        matched: bool = False
        if selected_sources.time.matches(pkt_desc):
            pkt_elapsed: int = time_elapsed.fixup(pkt.elapsedcount())
            matched = True
            match pkt_desc.message:
                case 'GNSS1PPS':
                    utc_second: int|None = pkt.get('utc_second')
                    utc_microsecond: int|None = pkt.get('utc_microsecond')
                    assert(utc_second is not None and utc_microsecond is not None)
                    time_table.add_point(pkt_elapsed, 'ref', utc_second + utc_microsecond / 1_000_000.0)
                case 'SystemTime':
                    date: int|None = pkt.get('date')
                    timestamp: float|None = pkt.get('timestamp')
                    assert(date is not None and timestamp is not None)
                    time_table.add_point(pkt_elapsed, 'ref', date * seconds_per_day + timestamp)
                case 'GNSS':
                    msg_date: int|None = pkt.get('msg_date')
                    msg_timestamp: float|None = pkt.get('msg_timestamp')
                    assert(msg_date is not None and msg_timestamp is not None)
                    time_table.add_point(pkt_elapsed, 'ref', msg_date * seconds_per_day + msg_timestamp)
                case 'ZDA':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.datestamp is not None and msg.timestamp is not None:
                        assert(isinstance(msg.datestamp, dt.date))
                        assert(isinstance(msg.timestamp, dt.time))
                        reftime = dt.datetime.combine(msg.datestamp, msg.timestamp)
                        time_table.add_point(pkt_elapsed, 'ref', reftime.timestamp())
                case 'RMC':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.datestamp is not None and msg.timestamp is not None:
                        assert(isinstance(msg.datestamp, dt.date))
                        assert(isinstance(msg.timestamp, dt.time))
                        reftime = dt.datetime.combine(msg.datestamp, msg.timestamp)
                        time_table.add_point(pkt_elapsed, 'ref', reftime.timestamp())
                case _:
                    raise NotImplementedError(f"Message type {pkt_desc.message} is not a valid source for reference time")
        if selected_sources.position.matches(pkt_desc):
            pkt_elapsed: int = position_elapsed.fixup(pkt.elapsedcount())
            matched = True
            match pkt_desc.message:
                case 'GNSSBinary':
                    raise NotImplementedError("GNSSBinary message handling not implemented")
                case 'GNSS':
                    latitude: float|None = pkt.get('latitude')
                    longitude: float|None = pkt.get('longitude')
                    assert(latitude is not None and longitude is not None)
                    position_table.add_points(pkt_elapsed, ['lat', 'lon'], [latitude, longitude])
                case 'GGA':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.latitude is not None and msg.longitude is not None:
                        assert(isinstance(msg.latitude, float) and isinstance(msg.longitude, float))
                        position_table.add_points(pkt_elapsed, ['lat', 'lon'], [msg.latitude, msg.longitude])
                case 'GLL':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.latitude is not None and msg.longitude is not None:
                        assert(isinstance(msg.latitude, float) and isinstance(msg.longitude, float))
                        position_table.add_points(pkt_elapsed, ['lat', 'lon'], [msg.latitude, msg.longitude])
                case _:
                    raise NotImplementedError(f"Message type {pkt_desc.message} is not a valid source for position")
        if selected_sources.depth.matches(pkt_desc):
            pkt_elapsed: int = depth_elapsed.fixup(pkt.elapsedcount())
            matched = True
            match pkt_desc.message:
                case 'Depth':
                    depth: float|None = pkt.get('depth')
                    assert(depth is not None)
                    depth_table.add_point(pkt_elapsed, 'z', depth)
                case 'DBT':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.depth_meters is not None:
                        depth = float(msg.depth_meters)
                        depth_table.add_point(pkt_elapsed, 'z', depth)
                case 'DPT':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.depth is not None:
                        depth = float(msg.depth)
                        depth_table.add_point(pkt_elapsed, 'z', depth)
                case _:
                    raise NotImplementedError(f"Message type {pkt_desc.message} is not a valid source for depth")
        if not matched:
            # Not matched for time, position, or depth: check for other uses
            match pkt_desc.message:
                case 'HDT':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.heading is not None:
                        pkt_elapsed: int = hdg_elapsed.fixup(pkt.elapsedcount())
                        hdg_table.add_point(pkt_elapsed, 'heading', float(msg.heading))
                case 'MWD':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.direction_true is not None and msg.wind_speed_metres is not None:
                        pkt_elapsed: int = wind_elapsed.fixup(pkt.elapsedcount())
                        wind_table.add_points(pkt_elapsed, ['direction', 'speed'],
                                             [float(msg.direction_true), float(msg.wind_speed_metres)])
                case 'MTW':
                    msg = parse_nmea0183_message(pkt, stats, verbose)
                    if msg.temperature is not None:
                        pkt_elapsed: int = wattemp_elapsed.fixup(pkt.elapsedcount())
                        wattemp_table.add_point(pkt_elapsed, 'temp', float(msg.temperature))
        pkt_count += 1

    if verbose:
        print('Reference time table length = ', time_table.n_points())
        print('Position table length = ', position_table.n_points())
        print('Depth observations = ', depth_table.n_points())
        print(stats)

    if depth_table.n_points() < 1:
        raise NoData()
        
    # Finally, do the interpolations to generate the output data, and package it up as a dictionary for return
    depth_timepoints = depth_table.ind()
    z_times = time_table.interpolate(['ref'], depth_timepoints)[0]
    z_lat, z_lon = position_table.interpolate(['lat', 'lon'], depth_timepoints)
    
    hdg_timepoints = hdg_table.ind()
    hdg_times = time_table.interpolate(['ref'], hdg_timepoints)[0]
    hdg_lat, hdg_lon = position_table.interpolate(['lat', 'lon'], hdg_timepoints)
    
    wt_timepoints = wattemp_table.ind()
    wt_times = time_table.interpolate(['ref'], wt_timepoints)[0]
    wt_lat, wt_lon = position_table.interpolate(['lat', 'lon'], wt_timepoints)
    
    wind_timepoints = wind_table.ind()
    wind_times = time_table.interpolate(['ref'], wind_timepoints)[0]
    wind_lat, wind_lon  = position_table.interpolate(['lat', 'lon'], wind_timepoints)

    source_data = {
        'loggername': logger_name,
        'platform': platform_name,
        'loggerversion': logger_version,
        'metadata': metadata,
        'algorithms': algorithms,
        'depth' : {
            't': z_times,
            'lat': z_lat,
            'lon': z_lon,
            'z': depth_table.var('z')
        },
        'heading' : {
            't': hdg_times,
            'lat': hdg_lat,
            'lon': hdg_lon,
            'heading': hdg_table.var('h')
        },
        'watertemp' : {
            't': wt_times,
            'lat': wt_lat,
            'lon': wt_lon,
            'temperature': wattemp_table.var('temp')
        },
        'wind' : {
            't': wind_times,
            'lat': wind_lat,
            'lon': wind_lon,
            'direction': wind_table.var('dir'),
            'speed': wind_table.var('spd')
        }
    }

    if process_algorithms:
        source_data = run_algorithms(source_data,
                                     source_data['algorithms'],
                                     AlgorithmPhase.AFTER_TIME_INTERP,
                                     filename,
                                     lineage,
                                     verbose)

    lineage.add_algorithm_element('TimeStampInterpolation',
                                  method='WIBL Processing Chain',
                                  algorithm=f'Linear Elapsed Time Interpolation',
                                  version=proc_version)
    assert(isinstance(source_data, dict))
    return source_data
