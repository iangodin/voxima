#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Markers are cue points written into a script's text, in every language, at the places that correspond:
//
//     en: These show {a}various ease{b} animations.
//     fr: Ceux-ci montrent {a}diverses animations{b} de lissage.
//
// They are never spoken and never drawn. Each language's narration gets a time for every marker, so whatever is
// animated can be tied to what is being said rather than to which word it is (words differ in number and length
// between languages; a marker means the same thing in all of them).
//
// Syntax: {name}, the name being letters, digits, '_' and '-'. Anything else in braces ("{a, b}") is ordinary text,
// and a doubled brace is a literal one: "{{a}}" is the text "{a}". A marker between two spaces leaves one.
//
// {seed=7}, anywhere in a line, is not a cue point: it says which take of that line to make (see utils/Voice.h), and
// belongs to that language alone. It is taken out the same way, with no space left by it at either end of the line. One
// that is not a usable seed, or a second in a line, throws: it would otherwise be read out.
struct Marker
{
	std::string name;
	size_t offset = 0; // byte offset in the text without the markers: it is just before the character at that offset
};

struct MarkedText
{
	std::string text;             // the text with the markers taken out
	std::vector<Marker> markers;  // in the order they appear
	std::optional<uint32_t> seed; // the line's {seed=N}
};

namespace markers_detail
{
inline uint32_t parse_seed( std::string_view digits, std::string_view line )
{
	uint64_t seed = 0;
	bool usable = !digits.empty();
	for ( const char c: digits )
	{
		usable = usable && c >= '0' && c <= '9' && seed <= UINT32_MAX;
		seed = seed * 10 + static_cast<uint64_t>( c - '0' );
	}
	if ( !usable || seed == 0 || seed > UINT32_MAX )
	{
		throw std::runtime_error( "in '" + std::string( line ) + "': a {seed=N} needs a whole number from 1 to 4294967295 (0 would not come out the same twice)" );
	}
	return static_cast<uint32_t>( seed );
}
}

inline MarkedText parse_markers( std::string_view marked )
{
	auto is_name_char = []( char c )
	{
		return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '-';
	};

	MarkedText out;
	size_t i = 0;
	while ( i < marked.size() )
	{
		const char c = marked[i];
		if ( c == '{' )
		{
			if ( i + 1 < marked.size() && marked[i + 1] == '{' )
			{
				out.text += '{'; // an escaped brace
				i += 2;
				continue;
			}

			constexpr std::string_view seed_tag = "{seed=";
			const size_t seed_close = marked.substr( i, seed_tag.size() ) == seed_tag ? marked.find( '}', i ) : std::string_view::npos;
			if ( seed_close != std::string_view::npos )
			{
				if ( out.seed )
				{
					throw std::runtime_error( "in '" + std::string( marked ) + "': a line has one {seed=N}" );
				}
				out.seed = markers_detail::parse_seed( marked.substr( i + seed_tag.size(), seed_close - i - seed_tag.size() ), marked );
				i = seed_close + 1;
				if ( i < marked.size() && marked[i] == ' ' && ( out.text.empty() || out.text.back() == ' ' ) )
				{
					++i;
				}
				else if ( i == marked.size() && !out.text.empty() && out.text.back() == ' ' )
				{
					out.text.pop_back();
					for ( auto &marker: out.markers )
					{
						marker.offset = std::min( marker.offset, out.text.size() );
					}
				}
				continue;
			}

			size_t j = i + 1;
			while ( j < marked.size() && is_name_char( marked[j] ) )
			{
				++j;
			}
			if ( j > i + 1 && j < marked.size() && marked[j] == '}' )
			{
				out.markers.push_back( { std::string( marked.substr( i + 1, j - i - 1 ) ), out.text.size() } );
				i = j + 1;
				// between two spaces it would leave two
				if ( !out.text.empty() && out.text.back() == ' ' && i < marked.size() && marked[i] == ' ' )
				{
					++i;
				}
				continue;
			}
		}
		else if ( c == '}' && i + 1 < marked.size() && marked[i + 1] == '}' )
		{
			out.text += '}'; // an escaped brace
			i += 2;
			continue;
		}

		out.text += c;
		++i;
	}
	return out;
}

// The text without its markers
inline std::string strip_markers( std::string_view marked )
{
	return parse_markers( marked ).text;
}
