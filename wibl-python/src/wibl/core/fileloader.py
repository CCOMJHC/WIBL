## \file fileloader.py
# \brief Read a binary data file from the SB2030 data logger
#
# The WIBL data file contains binary data packets that can encapsulate either specific
# NMEA2000 data packets (translated into a simpler format), or wrap a NMEA0183 sentence
# for later intepretation; some metadata and auxiliary packets are also allowed.  In order
# to do something useful, however, we need to read those packets into memory, and then
# fix up the timestamps associated with the packets in the case where they have not been
# added automatically by the logger (this doesn't happen with WIBL loggers, but can be the
# case where other loggers have their data translated into WIBL format for processing and
# submission to DCDB).
#
# Copyright 2021 Center for Coastal and Ocean Mapping & NOAA-UNH Joint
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

import json
from typing import Any
import datetime as dt

import pynmea2 as nmea

from wibl import __version__ as proc_version
from wibl.core import Lineage
from wibl.core.statistics import PktStats, PktFaults
import wibl.core.logger_file as LoggerFile
from wibl.core.logger_file.base import DataPacket
from wibl.core.algorithm import AlgorithmPhase, AlgorithmDescriptor
from wibl.core.algorithm.runner import run_algorithms
from wibl.core.source_selector import (
    SourceDescriptor,
    extract_packet_descriptor,
    get_nmea0183_message_type,
    SelectedSources,
    DataPort,
    selection_from_json
)

## Load the contents of a WIBL file and patch up any missing elapsed time entries
#
# We need to work over the data in a number of stages, so to avoid having to read the file
# more than once, we load all of the packets into memory first.  This allows the code to
# estimate statistics on how many packets have been read, and of what types (and if they have
# faults in their interpretation), and also to patch up any missing elapsed time entries on
# the packets (which can happen if another logger's data is translated into WIBL format for
# processing).
#
# \param filename       Filename to load for WIBL data
# \param verbose        Flag: set True to report more information on parsing.
# \param maxreports     Limit on how many errors should be reported before suppressing and summarising
# \param process_algorithms Flag: set to True to enable execution of algorithms for phase `AlgorithmPhase.ON_LOAD`
# \param strict_mode If True, raise exception if an error is encountered loading a packet. If False, print a warning message about the packet loading error.
# \param bad_talkers List of NMEA2000 talker IDs to filter from the input stream
# \param backup_op_spec Optional dictionary containing backup operational specifications to use if primary selection
#                       config is not available from the file.

# \return Tuple of PktStats, TimeSource, SelectedSources, a list of DataPacket, and a list of AlgorithmDescriptor entries from the file
def load_file(filename: str, lineage: Lineage, verbose: bool, maxreports: int, *,
              process_algorithms: bool = True,
              strict_mode: bool = False,
              bad_talkers: list[int] | None = None,
              backup_op_spec: dict[str, Any] | None = None) -> \
        tuple[PktStats, SelectedSources, list[DataPacket], list[AlgorithmDescriptor]]:
    """Load the entirety of a WIBL binary file into memory, in the process determining which data sources should be
       used for time, position, and depth information, fixing up any messages that don't have
       any elapsed time (i.e., time of reception) stamps.  This provides a set of data where it should
       be possible to continue processing without having to worry about missing information, although it
       does not guarantee that all of the data in the packets will be valid.

       Inputs:
            filename        Local filesystem name of the WIBL file to open and read
            lineage         `wibl.core.Lineage` instance used to track any processing done on data from `filename`
            verbose         Flag: set True to extra information on the process
            maxreports      Maximum number of errors per packet to report before summarising
            process_algorithms Flag: set to True to enable execution of algorithms for phase `AlgorithmPhase.ON_LOAD`
            strict_mode     Flag: raise exception if an error is encountered, or print warning
            bad_talkers     List of talker IDs to drop from the input stream, or None

        Outputs:
            stats           (PktStats) Statistics on which packets have been seen, and any problems
            time_source     (TimeSource) Indicator of which source of time should be used for real-time information
            selected_sources (SelectedSources) Selected sources for time, position, and depth from packet statistics
            packets         List[LoggerFile.DataPacket] List of packets derived from the WIBL file
            alg_desc        List[AlgorithmDescriptor] List of algorithms derived from the WIBL file
    """
    stats: PktStats = PktStats(maxreports)
    packets: list[DataPacket] = []
    alg_desc: list[AlgorithmDescriptor] = []
    selection_config: dict[str,Any] = {}

    # First read all packets so that we can find algorithm packets and build the inventory for source selection
    packets: list[DataPacket] = []
    algorithms_raw = []
    needs_elapsed_time_fixup = False
    packet_count = 0
    with open(filename, 'rb') as file:
        source = LoggerFile.PacketFactory(file, strict_mode=strict_mode)
        while source.has_more():
            pkt = source.next_packet()
            if pkt is not None:
                pkt_name = pkt.name()
                if pkt_name == 'SerialString':
                    pkt_name = get_nmea0183_message_type(pkt)
                    if not pkt_name:
                        stats.Fault(str(pkt), PktFaults.DecodeFault)
                        continue
                if pkt_name == 'Setup':
                    # Extract the setup dictionary from the Setup packet
                    setup_dict = getattr(pkt, 'setup', {})
                    if isinstance(setup_dict, dict):
                        # Look for a 'processing' attribute in the setup
                        processing_list = setup_dict.get('processing', [])
                        if isinstance(processing_list, list) and len(processing_list) > 0:
                            # Use the first processing configuration's 'select' attribute
                            first_proc = processing_list[0]
                            if isinstance(first_proc, dict):
                                selection_config = first_proc.get('select', {})
                    if verbose and selection_config:
                        print(f'Setup Packet Selection Config: {selection_config}')
                
                # Build inventory for source selection (extract packet attributes)
                packet_count += 1
                if pkt.elapsedcount() == 0:
                    needs_elapsed_time_fixup = True
                pkt_descriptor = extract_packet_descriptor(pkt)
                stats.Observed(pkt_descriptor)
                if pkt_descriptor.port == DataPort.NMEA2000 and bad_talkers is not None:
                    talker_id = getattr(pkt, 'talker_id', -1)
                    if talker_id >= 0:
                        # A talker is specified, so we need to attempt to filter
                        if talker_id in bad_talkers:
                            stats.Fault(pkt.name(), PktFaults.FilteredFault)
                        else:
                            packets.append(pkt)
                    else:
                        packets.append(pkt)
                else:
                    packets.append(pkt)
                # Check for algorithm packet
                if pkt_name == 'AlgorithmRequest':
                    algorithm: bytes | None = getattr(pkt, 'algorithm')
                    parameters: bytes | None = getattr(pkt, 'parameters')
                    if algorithm is not None and  parameters is not None:
                        algorithms_raw.append(AlgorithmDescriptor(name=algorithm.decode('UTF-8'),
                                                                params=parameters.decode('UTF-8'))
                        )
    # Store algorithm descriptors in a list using value-less dict, which are ordered by key,
    # to filter duplicates without using a set, which does not preserve order
    alg_desc = list(dict.fromkeys(algorithms_raw))
    del algorithms_raw

    if process_algorithms:
        filtered_packets = run_algorithms(packets, alg_desc, AlgorithmPhase.ON_LOAD,
                                          filename, lineage, verbose)
        assert(isinstance(filtered_packets, list))
        packets = filtered_packets

    # If no valid selection config from Setup packet, use fallback
    if not selection_config and backup_op_spec:
        print('WARNING: no selection configuration from file: going to backup configuration.')
        if 'processing' in backup_op_spec:
            processing_list = backup_op_spec['processing']
            if isinstance(processing_list, list) and len(processing_list) > 0:
                first_proc = processing_list[0]
                if isinstance(first_proc, dict):
                    selection_config = first_proc.get('select', {})
    
    # Determine selected sources using the configuration and packet inventory
    selected_sources = SelectedSources()
    if selection_config:
        if verbose:
            print(f'Effective Selection Config:\n{json.dumps(selection_config, indent=2)}')
        descriptors = selection_from_json(selection_config)
        selected_sources = stats.SelectSources(descriptors)
        selected_sources.update_lineage(lineage)
    else:
        print(f'WARNING: no output selection configuration determined from file, and no backup available.')
    
    if verbose:
        print(f'Selected sources: {selected_sources}')

    # Under some circumstances, it is possible that packets will have no elapsed time in them
    # and therefore cannot be time-interpolated to a real time.  This generally is because the
    # source (i.e., from a non-WIBL logger) doesn't record elapsed times.  The best we can do in
    # this case is to fabricate an elapsed time based on whatever times we have, and then assign
    # an elapsed time to what's left based on the assumption that they had to have appeared at
    # some point between bordering timestamped data.  It's messy, but it's the best you're going
    # to get from loggers that don't record decent data ...
    if needs_elapsed_time_fixup and selected_sources.time and selected_sources.time.port == DataPort.NMEA0183:
        # If we're using NMEA0183 strings for timing, then we have the possibility of there being
        # packets where there's no elapsed time stamp, and we need to unpack the NMEA string
        # for its real-time stamp, and then assign an elapsed time based on this.  This sets us up for
        # generating intermediate elapsed time estimates subsequently.
        lineage.add_algorithm_element('MakeElapsedTime', source='WIBL Processing', version=proc_version,
                                      comment='Generating elapsed time estimates from NMEA0183 packets because there are none in the file',
                                      parameters=selected_sources.time.to_dict())
        realtime_elapsed_zero = None
        for n in range(len(packets)):
            if packets[n].name() == 'SerialString' and packets[n].elapsedcount() == 0:
                pkt_descriptor = extract_packet_descriptor(packets[n])
                if pkt_descriptor.message is None:
                    continue
                if selected_sources.time.matches(pkt_descriptor):
                    data = getattr(packets[n], 'data', b'')
                    if len(data) < 11:
                        if verbose and stats.FaultCount(pkt_descriptor.message) < stats.fault_limit:
                            print(f'Error: short message {data}; ignoring.')
                        stats.Fault(pkt_descriptor.message, PktFaults.ShortMessage)
                    else:
                        try:
                            msg = nmea.parse(data.decode('UTF-8'))
                            if msg.datestamp is not None and msg.timestamp is not None:
                                assert(isinstance(msg.datestamp, dt.date) and isinstance(msg.timestamp, dt.time))
                                pkt_real_time = dt.datetime.combine(msg.datestamp, msg.timestamp)
                                if realtime_elapsed_zero is None:
                                    realtime_elapsed_zero = pkt_real_time.timestamp()
                                    packets[n].setelapsedcount(0)
                                else:
                                    packets[n].setelapsedcount(
                                        int(1_000_000.0*(pkt_real_time.timestamp() - realtime_elapsed_zero)))
                        except UnicodeDecodeError:
                            if verbose and stats.FaultCount(pkt_descriptor.message) < stats.fault_limit:
                                print(f'Error: unicode decode failure on NMEA string; ignoring.')
                            stats.Fault(pkt_descriptor.message, PktFaults.DecodeFault)
                            continue
                        except nmea.ParseError:
                            if verbose and stats.FaultCount(pkt_descriptor.message) < stats.fault_limit:
                                print(f'Error: parse error in NMEA string {data}; ignoring.')
                            stats.Fault(pkt_descriptor.message, PktFaults.ParseFault)
                            continue
                        except TypeError:
                            if verbose and stats.FaultCount(pkt_descriptor.message) < stats.fault_limit:
                                print(f'Error: type error unpacking NMEA string; ignoring.')
                            stats.Fault(pkt_descriptor.message, PktFaults.TypeFault)
                            continue
                if stats.FaultCount(pkt_descriptor.message) >= stats.fault_limit:
                    print(f'Warning: too many errors on NMEA0183 packet {pkt_descriptor.message}; suppressing further reporting.')
    
    # We now need to patch up any packets that don't have an elapsed time using the mean of the
    # two nearest (ahead and behind) packets with known elapsed times.  The algorithm here finds
    # pairs of elapsed times, and then fills in all of the packets with no elapsed times between
    # them.
    oldest_position = None
    for n in range(len(packets)):
        if packets[n].elapsedcount() == 0:
            if n > 0 and packets[n-1].elapsedcount() > 0:
                oldest_position = n - 1
        else:
            if oldest_position is not None:
                if n - oldest_position > 1:
                    # This means we hit the end of a potential bracket, so we need to process the elapsed times
                    target_elapsed_time = int((packets[oldest_position].elapsedcount() + packets[n].elapsedcount())/2.0)
                    for i in range(n - oldest_position - 1):
                        packets[oldest_position + 1 + i].setelapsedcount(target_elapsed_time)
                    oldest_position = None
    
    # Finally, we replace any timestamps that weren't interpolated to make sure that there's no question
    # that they're not valid.
    for n in range(len(packets)):
        if packets[n].elapsedcount() == 0:
            packets[n].setelapsedcount(-1)

    return stats, selected_sources, packets, alg_desc
