## \file source_selector.py
# \brief Determine which data sources to use for time, position, and depth from packet details
#
# This module provides functionality to analyze packet inventory against a JSON configuration
# describing available data sources, and determine which sources would be used for time,
# position, and depth information during processing.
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

from enum import Enum
from typing import Any
from wibl.core.logger_file.base import DataPacket
from wibl.core import Lineage
from wibl import __version__ as proc_version

class DataPort(Enum):
    NMEA0183 = 0    # Data on the NMEA0183 serial ports ("channel" attribute indicates which one)
    NMEA2000 = 1    # Data on the NMEA2000 bus
    IMU = 2         # Data from the Inertial Measurement Unit device, if available
    GNSS = 3        # Data from the Global Navigation Satellite System module, if available
    SYSTEM = 4      # System-level data, if available

DATA_PORT_NAME: dict[DataPort, str] = {
    DataPort.NMEA0183:  'NMEA0183',
    DataPort.NMEA2000:  'NMEA2000',
    DataPort.IMU:       'IMU',
    DataPort.GNSS:      'GNSS',
    DataPort.SYSTEM:    'SYSTEM'
}

class SourceDescriptor:
    """Encapsulates a selected data source (time, position, or depth)."""
    
    def __init__(self, port: DataPort|None, source: int|None, message: str|None, available: bool = False):
        """Initialize a source descriptor.
        
        Args:
            port: Port of the source (DataPort enum)
            source: Source identifier
            message: Message type
            available: Whether this source was found in the actual data
            available: Whether this source was found in the actual data (default: False)
        """
        self.port: DataPort|None = port
        self.source: int|None = source
        self.message: str|None = message

        # A specification must include a port and message to be valid
        if not self.port or not self.message:
            raise ValueError("Source descriptor must include both 'port' and 'message'")

        self.available = available
    
    def __repr__(self) -> str:
        return str(self.to_dict())

    def matches(self, other: 'SourceDescriptor') -> bool:
        # The port and message have to exist, and must match the source configuration for any match
        if self.port != other.port or self.message != other.message:
            return False

        if self.source is not None and other.source is not None:
            if self.source != other.source:
                return False
    
        return True

    def to_dict(self) -> dict[str, Any]:
        comp: dict[str, Any] = {}
        if self.port:
            comp['port'] = DATA_PORT_NAME[self.port]
        if self.source is not None:
            comp['source'] = self.source
        if self.message:
            comp['message'] = self.message
        comp['available'] = self.available
        return comp

class SelectedSources:
    """Encapsulates the selected sources for time, position, and depth."""
    
    def __init__(self):
        self.time: SourceDescriptor | None = None
        self.position: SourceDescriptor | None = None
        self.depth: SourceDescriptor | None = None
    
    def __repr__(self) -> str:
        return f"\n\ttime = {self.time}\n\tposition = {self.position}\n\tdepth = {self.depth}\n"

    def complete(self) -> bool:
        return self.time is not None and self.position is not None and self.depth is not None

    def update_lineage(self, lineage: Lineage) -> None:
        lineage.add_algorithm_element('SelectSources', source='WIBL Processing', version=proc_version,
                                      parameters=self.to_dict())

    def to_dict(self) -> dict[str, Any]:
        comp: dict[str, Any] = {}
        comp['time'] = self.time.to_dict() if self.time else None
        comp['position'] = self.position.to_dict() if self.position else None
        comp['depth'] = self.depth.to_dict() if self.depth else None
        return comp

def get_nmea0183_message_type(packet: DataPacket) -> str | None:
    """Extract the NMEA0183 message type from a SerialString packet.

    Args:
        packet: The DataPacket object to extract the message type from

    Returns:
        The NMEA0183 message type (chars 3-5 of the sentence) if available, otherwise None
    """
    try:
        data = getattr(packet, 'data', b'')
        if isinstance(data, bytes) and len(data) >= 6:
            return data[3:6].decode('utf-8', errors='ignore')
    except Exception:
        pass
    return None

def extract_packet_descriptor(packet: DataPacket) -> SourceDescriptor:
    """Extract relevant attributes from a packet based on its type.
    
    This recognises the set of DataPacket types that are needed to source selection, and
    extracts from them the port (input method), source (talker_id for NMEA2000, or channel
    for NMEA0183), and message type (the name of the source packet for NMEA2000 or GNSS,
    and the NMEA0183 sentence type (extracted from the sentence itself) for NMEA0183 packets).
    Note that not all possible packets are recognised; if a packet type is not recognised, the returned SourceDescriptor may have None for its port, source, or message attributes.
    
    Args:
        packet: The DataPacket object to extract attributes from
    Returns:
        SourceDescriptor object with packet attributes
    """
        
    port: DataPort|None = None
    source: int|None = None
    message: str|None = packet.name()

    match message:
        case 'SystemTime':
            source = getattr(packet, 'talker_id', None)
            port = DataPort.NMEA2000
        case 'GNSS':
            source = getattr(packet, 'talker_id', None)
            port = DataPort.NMEA2000
        case 'Depth':
            source = getattr(packet, 'talker_id', None)
            port = DataPort.NMEA2000
        case 'SerialString':
            source = getattr(packet, 'channel', None)
            port = DataPort.NMEA0183
            message = get_nmea0183_message_type(packet)
        case 'GNSS1PPS':
            port = DataPort.GNSS
        case 'GNSSBinary':
            port = DataPort.GNSS
        case _:
            port = DataPort.SYSTEM

    return SourceDescriptor(port=port, source=source, message=message)

def selection_to_descriptor(selection: dict[str, Any]) -> SourceDescriptor:
    """Convert a selection dictionary to a SourceDescriptor object.

    Args:
        selection: A dictionary with keys 'port', 'source', and 'message'

    Returns:
        SourceDescriptor object with the corresponding attributes
    """

    rawport: str|None = selection.get('port', None)
    source: int|None = selection.get('source', None)
    message: str|None = selection.get('message', None)

    if rawport is not None:
        match rawport.upper():
            case 'NMEA2000':
                port = DataPort.NMEA2000
            case 'NMEA0183':
                port = DataPort.NMEA0183
            case 'GNSS':
                port = DataPort.GNSS
            case 'SYSTEM':
                port = DataPort.SYSTEM
            case _:
                port = None
    else:
        port = None

    return SourceDescriptor(port=port, source=source, message=message)

def selection_from_json(json_data: dict[str, Any]) -> dict[str, list[SourceDescriptor]]:
    result: dict[str, list[SourceDescriptor]] = {}
    for key, selections in json_data.items():
        if isinstance(selections, list):
            result[key] = [selection_to_descriptor(sel) for sel in selections if isinstance(sel, dict)]
        else:
            result[key] = []
    return result
