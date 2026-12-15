/*! \file CommandParsing.h
 *  \brief Helpers for picking apart the parameters of commands for the command processor
 *
 * The command processor gets simple space-separated text.  These helpers do strict parsing of the
 * pieces, so that (for example) a non-numeric parameter is an error rather than silently being zero.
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

#ifndef __COMMAND_PARSING_H__
#define __COMMAND_PARSING_H__

#include <Arduino.h>

namespace cmdparse {

/// \brief Split off the first space-delimited word of a string
String FirstWord(String const& text, String& rest);
/// \brief Convert a string of decimal digits (and nothing else) to a number in a given range
bool ParseUInt(String const& text, uint32_t& value, uint32_t min_value, uint32_t max_value);
/// \brief Convert a string of digits with an optional decimal point to a number greater than zero
bool ParsePositiveFloat(String const& text, float& value);
/// \brief Convert exactly "on" or "off" to a boolean state
bool ParseOnOff(String const& text, bool& state);

}

#endif
