/*! \file CommandParsing.cpp
 *  \brief Helpers for picking apart the parameters of commands for the command processor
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

#include "CommandParsing.h"

namespace cmdparse {

/// Split off the first word of a string, where words are separated by a single space.  The remainder of the
/// string (after the single space, and otherwise unchanged) is returned in \a rest, which is empty if there is
/// only one word.  The \a rest string must not be the same object as \a text.
///
/// \param text String to split
/// \param rest Output: everything after the first space in \a text
/// \return The first word of \a text

String FirstWord(String const& text, String& rest)
{
    int space = text.indexOf(' ');
    if (space < 0) {
        rest = "";
        return text;
    }
    rest = text.substring(space + 1);
    return text.substring(0, space);
}

/// Convert a string to an unsigned number.  Unlike the Arduino \a String::toInt(), which returns zero for
/// anything it doesn't understand, this only accepts strings that consist entirely of decimal digits, and
/// checks that the value is within the range given.
///
/// \param text         String to convert
/// \param value        Output: the number (unchanged if the conversion fails)
/// \param min_value    Smallest acceptable value
/// \param max_value    Largest acceptable value
/// \return True if the string is a number in range, otherwise false

bool ParseUInt(String const& text, uint32_t& value, uint32_t min_value, uint32_t max_value)
{
    if (text.length() == 0 || text.length() > 10) return false;
    uint64_t number = 0;
    for (unsigned int i = 0; i < text.length(); ++i) {
        char c = text[i];
        if (c < '0' || c > '9') return false;
        number = number * 10 + (c - '0');
    }
    if (number < min_value || number > max_value) return false;
    value = static_cast<uint32_t>(number);
    return true;
}

/// Convert a string to a floating point number that is strictly positive.  The string has to be decimal
/// digits with at most one decimal point (so no sign, exponent, or trailing characters), and at least one digit.
///
/// \param text     String to convert
/// \param value    Output: the number (unchanged if the conversion fails)
/// \return True if the string was a positive number, otherwise false

bool ParsePositiveFloat(String const& text, float& value)
{
    bool seen_digit = false, seen_point = false;
    for (unsigned int i = 0; i < text.length(); ++i) {
        char c = text[i];
        if (c >= '0' && c <= '9') {
            seen_digit = true;
        } else if (c == '.' && !seen_point) {
            seen_point = true;
        } else {
            return false;
        }
    }
    if (!seen_digit) return false;
    float number = text.toFloat();
    if (!(number > 0.0f)) return false;
    value = number;
    return true;
}

/// Convert the strings "on" and "off" (only) to a boolean state.
///
/// \param text     String to convert
/// \param state    Output: true for "on", false for "off" (unchanged if the conversion fails)
/// \return True if the string was "on" or "off", otherwise false

bool ParseOnOff(String const& text, bool& state)
{
    if (text == "on") {
        state = true;
    } else if (text == "off") {
        state = false;
    } else {
        return false;
    }
    return true;
}

}
