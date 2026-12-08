#!/usr/bin/env python3
##\file evaluate-source.py
# \brief Evaluate data source selections from a JSON configuration file
#
# This script reads a JSON file describing data sources for timestamped depth
# in a data collection system. It analyzes the selection priorities for time,
# position, and depth data sources. If provided with a data file, it uses
# PacketFactory to inventory the file contents and determine which sources
# would actually be used.
#
# Copyright 2026 Center for Coastal and Ocean Mapping & NOAA-UNH Joint
# Hydrographic Center, University of New Hampshire.

import json
import sys
import argparse
from pathlib import Path
from typing import Any

# Add the src directory to the Python path to allow importing wibl modules
_script_dir = Path(__file__).parent.resolve()
_project_root = _script_dir.parent.parent
_src_dir = _project_root / 'src'
if str(_src_dir) not in sys.path:
    sys.path.insert(0, str(_src_dir))


def format_source(source: dict[str, Any]) -> str:
    """Format a source entry as a readable string."""
    parts = []
    if 'port' in source:
        parts.append(f"port={source['port']}")
    if 'source' in source:
        parts.append(f"source={source['source']}")
    if 'message' in source:
        parts.append(f"message={source['message']}")
    return ', '.join(parts)


def analyze_selection_config(config_path: str) -> None:
    """Analyze the JSON configuration file and display source selections."""
    try:
        with open(config_path, 'r') as f:
            config = json.load(f)
    except FileNotFoundError:
        print(f"Error: Configuration file not found: {config_path}")
        sys.exit(1)
    except json.JSONDecodeError as e:
        print(f"Error: Failed to parse JSON file: {e}")
        sys.exit(1)

    if 'processing' not in config:
        print("Error: No 'processing' attribute found in configuration")
        sys.exit(1)

    processing_list = config['processing']
    if not isinstance(processing_list, list):
        print("Error: 'processing' attribute must be a list")
        sys.exit(1)

    print(f"Found {len(processing_list)} processing configuration(s)\n")

    for proc_config in processing_list:
        if 'name' not in proc_config:
            print("Warning: Processing configuration missing 'name' attribute")
            continue

        name = proc_config['name']
        print(f"Processing Configuration: {name}")
        print("=" * 70)

        if 'select' not in proc_config:
            print("  No 'select' attribute found")
            print()
            continue

        select = proc_config['select']
        if not isinstance(select, dict):
            print("  Error: 'select' attribute must be a dictionary")
            print()
            continue

        # Process each data type
        for data_type in ['time', 'position', 'depth']:
            if data_type not in select:
                print(f"  {data_type.upper():10}: No sources defined")
                continue

            sources = select[data_type]
            if not isinstance(sources, list):
                print(f"  {data_type.upper():10}: Sources must be a list")
                continue

            print(f"  {data_type.upper():10}: {len(sources)} source(s) in priority order")
            for i, source in enumerate(sources, 1):
                if not isinstance(source, dict):
                    print(f"    {i}. [Invalid source: not a dictionary]")
                    continue
                formatted = format_source(source)
                print(f"    {i}. {formatted}")

        print()


def extract_packet_attributes(packet: Any, packet_name: str) -> dict[str, Any]:
    """Extract relevant attributes from a packet based on its type."""
    attributes = {}

    if packet_name == 'SystemTime':
        attributes['talker_id'] = getattr(packet, 'talker_id', None)
        attributes['message_type'] = 'SystemTime'
        attributes['port'] = 'nmea2000'
    elif packet_name == 'GNSS':
        attributes['talker_id'] = getattr(packet, 'talker_id', None)
        attributes['message_type'] = 'GNSS'
        attributes['port'] = 'nmea2000'
    elif packet_name == 'Depth':
        attributes['talker_id'] = getattr(packet, 'talker_id', None)
        attributes['message_type'] = 'Depth'
        attributes['port'] = 'nmea2000'
    elif packet_name == 'SerialString':
        attributes['channel'] = getattr(packet, 'channel', None)
        attributes['port'] = 'nmea0183'
        # Extract message type from NMEA0183 sentence (chars 3-5)
        try:
            data = getattr(packet, 'data', b'')
            if isinstance(data, bytes):
                data = data.decode('utf-8', errors='ignore')
            if len(data) >= 6:
                attributes['message_type'] = data[3:6]
            else:
                attributes['message_type'] = None
        except Exception:
            attributes['message_type'] = None
    elif packet_name == 'GNSS1PPS':
        attributes['port'] = 'gnss'
        attributes['message_type'] = '1PPS'
    elif packet_name == 'GNSSBinary':
        attributes['port'] = 'gnss'
        attributes['message_type'] = 'GNSSBinary'

    return attributes


def analyze_data_file(data_file_path: str) -> dict[str, dict[str, Any]]:
    """Analyze a WIBL data file and inventory its contents with attributes."""
    try:
        # Import here to avoid dependency if not needed
        import wibl.core.logger_file as LoggerFile
        from wibl.core.statistics import PktStats
    except ImportError:
        print("Error: Unable to import WIBL modules")
        return {}

    try:
        with open(data_file_path, 'rb') as f:
            factory = LoggerFile.PacketFactory(f)
            stats = PktStats(fault_limit=10)

            packet_count = 0
            packet_details = {}  # packet_name -> list of attribute dicts

            while factory.has_more():
                packet = factory.next_packet()
                if packet is None:
                    break
                packet_count += 1
                pkt_name = packet.name()
                stats.Observed(pkt_name)

                # Extract relevant attributes from packet
                attributes = extract_packet_attributes(packet, pkt_name)
                if pkt_name not in packet_details:
                    packet_details[pkt_name] = []
                packet_details[pkt_name].append(attributes)

    except FileNotFoundError:
        print(f"Error: Data file not found: {data_file_path}")
        return {}
    except Exception as e:
        print(f"Error reading data file: {e}")
        print("Note: The test data file may use an unsupported WIBL file format version.")
        return {}

    # Build inventory of observed packets
    inventory: dict[str, dict[str, Any]] = {}
    for packet_name in stats.packets:
        if stats.Seen(packet_name):
            count = stats.packets[packet_name].observed
            inventory[packet_name] = {
                'count': count,
                'details': packet_details.get(packet_name, [])
            }

    print(f"Data file inventory: {packet_count} packets total")
    print("Packet types observed:")
    for packet_name in sorted(inventory.keys()):
        count = inventory[packet_name]['count']
        print(f"  {packet_name:20}: {count:6} packets")
    print()

    return inventory


def source_matches_packet(source: dict[str, Any], packet_name: str, 
                         packet_attrs: dict[str, Any]) -> bool:
    """Check if a configured source matches a packet with its attributes."""
    
    source_port = source.get('port')
    source_id = source.get('source')
    source_message = source.get('message')

    # For GNSS port with GNSS packet: not a match (GNSS is NMEA2000)
    if source_port == 'gnss' and packet_name == 'GNSS':
        return False

    # For GNSS port with GNSS1PPS: match if message is implicit (time sources)
    if source_port == 'gnss' and packet_name == 'GNSS1PPS':
        return True

    # For GNSS port with GNSSBinary: match if message is implicit (position sources)
    if source_port == 'gnss' and packet_name == 'GNSSBinary':
        return True

    # For NMEA2000 messages (SystemTime, GNSS, Depth)
    if source_port == 'nmea2000':
        pkt_port = packet_attrs.get('port')
        if pkt_port != 'nmea2000':
            return False

        # Check message type
        pkt_message = packet_attrs.get('message_type')
        if source_message and pkt_message != source_message:
            return False

        # Check talker_id if specified
        if source_id is not None:
            pkt_talker_id = packet_attrs.get('talker_id')
            if pkt_talker_id != source_id:
                return False

        return True

    # For NMEA0183 messages (SerialString)
    if source_port == 'nmea0183':
        pkt_port = packet_attrs.get('port')
        if pkt_port != 'nmea0183':
            return False

        # Check message type (extract from NMEA sentence)
        pkt_message = packet_attrs.get('message_type')
        if source_message and pkt_message != source_message:
            return False

        # Check channel if specified
        if source_id is not None:
            pkt_channel = packet_attrs.get('channel')
            if pkt_channel != source_id:
                return False

        return True

    return False


def determine_active_sources(config_path: str, data_file_path: str) -> None:
    """Determine which sources from config are active in the data file."""
    try:
        with open(config_path, 'r') as f:
            config = json.load(f)
    except (FileNotFoundError, json.JSONDecodeError) as e:
        print(f"Error reading configuration: {e}")
        return

    inventory = analyze_data_file(data_file_path)
    if not inventory:
        print("Could not analyze data file")
        return

    print("Mapping Configuration Sources to Active Data")
    print("=" * 70)

    # Extract the configuration's select attribute for the first processing config
    if config.get('processing') and len(config['processing']) > 0:
        select_config = config['processing'][0].get('select', {})

        for data_type in ['time', 'position', 'depth']:
            print(f"\n{data_type.upper()}:")
            if data_type not in select_config:
                print("  No configuration sources defined")
                continue

            sources = select_config[data_type]
            matched = False
            first_match = None

            for i, source in enumerate(sources, 1):
                # Check if this source has matching packets in the inventory
                found_in_file = False
                matching_packets = []

                for packet_name, pkt_info in inventory.items():
                    for pkt_attrs in pkt_info.get('details', []):
                        if source_matches_packet(source, packet_name, pkt_attrs):
                            found_in_file = True
                            if packet_name not in matching_packets:
                                matching_packets.append(packet_name)
                            break

                status = "✓ AVAILABLE" if found_in_file else "✗ NOT AVAILABLE"
                if found_in_file and first_match is None:
                    first_match = (i, format_source(source), matching_packets)

                print(f"  Priority {i}: {format_source(source):45} {status}")
                matched = matched or found_in_file

            if first_match:
                pkts_str = ', '.join(first_match[2])
                print(f"  >>> SELECTED: Priority {first_match[0]} ({pkts_str}) <<<")
            else:
                print(f"  >>> NO SUITABLE SOURCE AVAILABLE IN FILE <<<")

    else:
        print("No processing configuration found")


def main():
    parser = argparse.ArgumentParser(
        description='Evaluate data source selections from WIBL configuration file'
    )
    parser.add_argument(
        'config',
        help='Path to the JSON configuration file'
    )
    parser.add_argument(
        'datafile',
        nargs='?',
        help='Optional path to a WIBL data file for inventory analysis'
    )

    args = parser.parse_args()

    # Analyze the configuration
    print("Analyzing Configuration File")
    print("=" * 70)
    print(f"Configuration: {args.config}\n")
    analyze_selection_config(args.config)

    # If data file is provided, analyze it
    if args.datafile:
        print("Analyzing Data File")
        print("=" * 70)
        print(f"Data file: {args.datafile}\n")
        determine_active_sources(args.config, args.datafile)


if __name__ == '__main__':
    main()
