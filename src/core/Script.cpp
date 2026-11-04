
#include <stdexcept>
#include "Script.h"

#include <utils/Language.h>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <locale>
#include <set>
#include <sstream>
#include <algorithm>

using namespace huml;

namespace
{
Pronunciations read_pronunciations( const Value &root, const std::string &file )
{
	Pronunciations list;
	const Value &section = root["pronounce"];
	if ( section.is_missing() )
	{
		return list;
	}
	if ( !section.is_dict() )
	{
		throw std::runtime_error( file + ".huml: `pronounce::` is a dict of what is written and how it is said, in quotes" );
	}
	for ( const auto &[written, spoken]: section.as_dict() )
	{
		if ( written.empty() || !spoken.is_string() )
		{
			throw std::runtime_error( file + ".huml: in `pronounce::`, '" + written + "' has to be said as some text, in quotes" );
		}
		list.emplace_back( written, spoken.as_string() );
	}
	return list;
}

// Written the same way whatever the script wrote (0.30 and 0.3), and in any locale: it goes in the cache key as well as to the model
std::string setting_text( double value )
{
	std::ostringstream out;
	out.imbue( std::locale::classic() );
	out << value;
	return out.str();
}

Voice read_voice( const std::string &name, const Value &value, const std::string &file )
{
	const std::string where = file + ".huml: in `voices::`, '" + name + "' ";
	Voice voice;
	if ( value.is_string() )
	{
		voice.clip = value.as_string();
		return voice;
	}
	if ( !value.is_dict() )
	{
		throw std::runtime_error( where + "has to be a reference clip in quotes, or a dict with a `clip`" );
	}
	static const std::set<std::string, std::less<>> NUMBERS = { "exaggeration", "guidance_scale", "min_p", "repetition_penalty", "temperature", "top_p" };
	for ( const auto &[key, setting]: value.as_dict() )
	{
		if ( key == "clip" )
		{
			if ( !setting.is_string() )
			{
				throw std::runtime_error( where + "has to have its `clip` in quotes" );
			}
			voice.clip = setting.as_string();
		}
		else if ( key == "seed" )
		{
			if ( !setting.is_int() || setting.as_int() < 1 || setting.as_int() > UINT32_MAX )
			{
				throw std::runtime_error( where + "needs a seed that is a whole number from 1 to 4294967295 (0 would not come out the same twice)" );
			}
			voice.settings.seed = static_cast<uint32_t>( setting.as_int() );
		}
		else if ( NUMBERS.contains( key ) )
		{
			const double number = setting.is_int() ? static_cast<double>( setting.as_int() ) : setting.is_double() ? setting.as_double() : NAN;
			if ( !std::isfinite( number ) )
			{
				throw std::runtime_error( where + "needs a number for `" + key + "`" );
			}
			voice.settings.options[key] = setting_text( number );
		}
		else
		{
			throw std::runtime_error(
				where + "has `" + key + "`, which is not a setting: there is clip, seed, guidance_scale, exaggeration, temperature, repetition_penalty, min_p and top_p" );
		}
	}
	if ( voice.clip.empty() )
	{
		throw std::runtime_error( where + "has no `clip`" );
	}
	return voice;
}

std::map<std::string, Voice, std::less<>> read_voices( const Value &root, const std::string &file )
{
	std::map<std::string, Voice, std::less<>> voices;
	const Value &section = root["voices"];
	if ( section.is_missing() )
	{
		return voices;
	}
	if ( !section.is_dict() )
	{
		throw std::runtime_error( file + ".huml: `voices::` is a dict of narrators and their reference clips" );
	}
	for ( const auto &[name, value]: section.as_dict() )
	{
		voices[name] = read_voice( name, value, file );
	}
	return voices;
}
}

const Voice &Script::voice( std::string_view lang, std::string_view name ) const
{
	const auto voices = _voices.find( lang );
	if ( voices != _voices.end() )
	{
		const auto found = voices->second.find( name );
		if ( found != voices->second.end() )
		{
			return found->second;
		}
	}
	throw std::runtime_error( "no voice '" + std::string( name ) + "' in the `voices::` of the " + std::string( lang ) + " script" );
}

bool Script::load( std::string lang )
{
	if ( _native_scripts.find( lang ) != _native_scripts.end() )
	{
		// Already loaded
		if ( std::find( _languages.begin(), _languages.end(), lang ) == _languages.end() )
		{
			_languages.push_back( lang ); // and in use again
		}
		return true;
	}

	// Try the exact requested tag first, then progressively less specific
	// BCP-47 fallbacks (e.g. "en-CA" -> "en") when no file exists for the
	// exact tag. Whichever file actually supplied the content, the result is
	// still stored under the tag the caller asked for, so later lookups
	// (fetch(), TTS language derivation, subtitle/track metadata) stay keyed
	// on what was requested rather than silently rewritten.
	for ( const auto &candidate: language::fallback_chain( lang ) )
	{
		Value root;
		try
		{
			root = load_recursive( candidate );
		}
		catch ( ... )
		{
			continue;
		}
		_pronunciations[lang] = read_pronunciations( root, candidate ); // (a mistake here is a mistake, not a reason to look further)
		_voices[lang] = read_voices( root, candidate );
		_native_scripts[lang] = root;
		_languages.push_back( lang );
		return true;
	}

	return false;
}

void Script::select_languages( const std::vector<std::string> &languages )
{
	if ( languages.empty() )
	{
		throw std::invalid_argument( "select_languages needs at least one language" );
	}
	for ( const auto &lang: languages )
	{
		if ( _native_scripts.find( lang ) == _native_scripts.end() )
		{
			throw std::invalid_argument( "language not loaded: " + lang );
		}
	}
	_languages = languages;
}

Value Script::load_recursive( const std::string &lang )
{
	auto path = _directory / ( lang + ".huml" );
	std::ifstream is( path );
	if ( !is.is_open() )
	{
		throw std::runtime_error( "unable to open file " + path.string() );
	}

	std::stringstream ss;
	ss << is.rdbuf();
	std::string source = ss.str();

	Parser parser( source );
	ParseResult result = parser.parse();
	if ( !std::holds_alternative<Value>( result ) )
	{
		const auto &error = std::get<ParseError>( result );
		throw std::runtime_error(
			path.string() + ": " + error.message + " at line " + std::to_string( error.line ) );
	}

	Value current = std::get<Value>( result );
	const Value &inherit = current["meta"]["inherit"];
	if ( inherit.is_string() )
	{
		Value parent = load_recursive( inherit.as_string() );
		return merge( parent, current );
	}

	return current;
}

