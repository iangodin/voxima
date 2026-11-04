#include <catch2/catch_test_macros.hpp>

#include <core/Script.h>
#include <tts/TTSClient.h>
#include <utils/AltText.h>
#include <utils/Markers.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
// Scripts in a folder of their own; each file's text is what follows `voices::`
struct Scripts
{
	std::filesystem::path directory = std::filesystem::temp_directory_path() / "voxima-test-voice";
	Script script;

	Scripts()
	{
		std::filesystem::remove_all( directory );
		std::filesystem::create_directories( directory );
		script.set_directory( directory );
	}

	~Scripts()
	{
		std::filesystem::remove_all( directory );
	}

	void write( const std::string &lang, const std::string &voices, const std::string &inherit = "null" )
	{
		std::ofstream( directory / ( lang + ".huml" ) )
			<< "meta::\n  lang: \"" << lang << "\"\n  inherit: " << inherit << "\n\nvoices::\n" << voices;
	}
};

const std::string MODEL = "chatterbox-q8_0.gguf";
const std::string TEXT = "Hello there.";
const std::filesystem::path CLIP = "voices/a.wav";
}

TEST_CASE( "A voice is a clip, or a clip with settings", "[voice]" )
{
	Scripts scripts;
	scripts.write(
		"en",
		"  plain: \"a.wav\"\n"
		"  tuned::\n"
		"    clip: \"b.wav\"\n"
		"    guidance_scale: 0.30\n"
		"    exaggeration: 1\n"
		"    temperature: 0.8\n"
		"    repetition_penalty: 1.2\n"
		"    min_p: 0.05\n"
		"    top_p: 1.0\n"
		"    seed: 42\n" );
	REQUIRE( scripts.script.load( "en" ) );

	const Voice &plain = scripts.script.voice( "en", "plain" );
	CHECK( plain.clip == "a.wav" );
	CHECK( plain.settings.options.empty() );
	CHECK_FALSE( plain.settings.seed );

	const Voice &tuned = scripts.script.voice( "en", "tuned" );
	CHECK( tuned.clip == "b.wav" );
	CHECK( tuned.settings.options.at( "guidance_scale" ) == "0.3" );
	CHECK( tuned.settings.options.at( "exaggeration" ) == "1" );
	CHECK( tuned.settings.options.at( "temperature" ) == "0.8" );
	CHECK( tuned.settings.options.at( "repetition_penalty" ) == "1.2" );
	CHECK( tuned.settings.options.at( "min_p" ) == "0.05" );
	CHECK( tuned.settings.options.at( "top_p" ) == "1" );
	CHECK( tuned.settings.seed == 42u );

	CHECK_THROWS( scripts.script.voice( "en", "nobody" ) );
	CHECK_THROWS( scripts.script.voice( "fr", "plain" ) );
}

TEST_CASE( "A script that inherits a voice can change one setting of it", "[voice]" )
{
	Scripts scripts;
	scripts.write( "en", "  narrator::\n    clip: \"a.wav\"\n    guidance_scale: 0.3\n    seed: 42\n" );
	scripts.write( "en-GB", "  narrator::\n    guidance_scale: 0.4\n", "\"en\"" );
	REQUIRE( scripts.script.load( "en-GB" ) );

	const Voice &voice = scripts.script.voice( "en-GB", "narrator" );
	CHECK( voice.clip == "a.wav" );
	CHECK( voice.settings.options.at( "guidance_scale" ) == "0.4" );
	CHECK( voice.settings.seed == 42u );
}

TEST_CASE( "A mistake in a voice is found when the script is loaded", "[voice]" )
{
	const auto loading = []( const std::string &voices )
	{
		Scripts scripts;
		scripts.write( "en", voices );
		return scripts.script.load( "en" );
	};
	CHECK_THROWS( loading( "  narrator: 5\n" ) );
	CHECK_THROWS( loading( "  narrator::\n    guidance_scale: 0.3\n" ) );        // no clip
	CHECK_THROWS( loading( "  narrator::\n    clip: 5\n" ) );
	CHECK_THROWS( loading( "  narrator::\n    clip: \"a\"\n    guidance: 0.3\n" ) ); // not a setting
	CHECK_THROWS( loading( "  narrator::\n    clip: \"a\"\n    top_p: \"high\"\n" ) );
	CHECK_THROWS( loading( "  narrator::\n    clip: \"a\"\n    seed: 0\n" ) );    // not the same twice
	CHECK_THROWS( loading( "  narrator::\n    clip: \"a\"\n    seed: -1\n" ) );
	CHECK_THROWS( loading( "  narrator::\n    clip: \"a\"\n    seed: 4294967296\n" ) );
	CHECK_THROWS( loading( "  narrator::\n    clip: \"a\"\n    seed: 1.5\n" ) );
	CHECK( loading( "  narrator::\n    clip: \"a\"\n    seed: 4294967295\n" ) );
}

TEST_CASE( "A line's seed is taken out of the line", "[voice]" )
{
	const auto plain = parse_markers( "Just words." );
	CHECK_FALSE( plain.seed );

	const auto first = parse_markers( "{seed=7}A line." );
	CHECK( first.seed == 7u );
	CHECK( first.text == "A line." );

	// No space is left by it, at either end or in the middle
	CHECK( parse_markers( "{seed=7} A line." ).text == "A line." );
	CHECK( parse_markers( "A line. {seed=7}" ).text == "A line." );
	CHECK( parse_markers( "A {seed=7} line." ).text == "A line." );
	CHECK( parse_markers( "A {seed=7} line." ).seed == 7u );
	CHECK( strip_markers( "{seed=7} A line." ) == "A line." );

	// It is not a cue point, so the languages need not agree on it
	const auto marked = parse_markers( "{seed=4294967295}Watch {a}this." );
	CHECK( marked.seed == 4294967295u );
	REQUIRE( marked.markers.size() == 1 );
	CHECK( marked.markers[0].name == "a" );
	CHECK( marked.markers[0].offset == 6 );

	const auto at_end = parse_markers( "Watch {a} {seed=7}" );
	CHECK( at_end.text == "Watch" );
	REQUIRE( at_end.markers.size() == 1 );
	CHECK( at_end.markers[0].offset == 5 );

	// A literal one, and one that never closes, are text
	CHECK( parse_markers( "{{seed=7}}" ).text == "{seed=7}" );
	CHECK_FALSE( parse_markers( "{{seed=7}}" ).seed );
	CHECK( parse_markers( "{seed=7" ).text == "{seed=7" );
}

TEST_CASE( "A seed that cannot be used is not read out", "[voice]" )
{
	CHECK_THROWS( parse_markers( "{seed=0}A line." ) );
	CHECK_THROWS( parse_markers( "{seed=}A line." ) );
	CHECK_THROWS( parse_markers( "{seed=abc}A line." ) );
	CHECK_THROWS( parse_markers( "{seed=-1}A line." ) );
	CHECK_THROWS( parse_markers( "{seed=4294967296}A line." ) );
	CHECK_THROWS( parse_markers( "{seed=99999999999999999999999999}A line." ) );
	CHECK_THROWS( parse_markers( "{seed=1}A {seed=2}line." ) );
}

TEST_CASE( "A line's seed gets through written and spoken text", "[voice]" )
{
	const Pronunciations words = { { "seed", "planted" }, { "HLG", "hybrid log gamma" } };
	const AltText alt = parse_alt_text( "{seed=7}The seed of HLG.", words );
	const MarkedText spoken = parse_markers( alt.spoken );
	CHECK( spoken.seed == 7u );
	CHECK( spoken.text == "The planted of hybrid log gamma." );
	CHECK( parse_markers( alt.written ).text == "The seed of HLG." );
}

TEST_CASE( "Speech made without settings is still found in the cache", "[voice]" )
{
	// What this was called before there were settings: changing it would lose hours of speech
	CHECK( tts::speech_cache_name( MODEL, TEXT, CLIP, "en", 1.0f ) == "d3d3a674367d162c" );
}

TEST_CASE( "Settings and seeds are takes of their own in the cache", "[voice]" )
{
	const std::string none = tts::speech_cache_name( MODEL, TEXT, CLIP, "en", 1.0f );

	const auto named = []( const SpeechSettings &settings ) { return tts::speech_cache_name( MODEL, TEXT, CLIP, "en", 1.0f, settings ); };

	SpeechSettings seven;
	seven.seed = 7;
	SpeechSettings eight;
	eight.seed = 8;
	SpeechSettings low;
	low.options["guidance_scale"] = "0.3";
	SpeechSettings high;
	high.options["guidance_scale"] = "0.4";
	SpeechSettings exaggerated;
	exaggerated.options["exaggeration"] = "0.3";

	CHECK( named( seven ) != none );
	CHECK( named( seven ) != named( eight ) );
	CHECK( named( low ) != none );
	CHECK( named( low ) != named( high ) );
	CHECK( named( low ) != named( exaggerated ) );

	// However they were put together
	SpeechSettings one;
	one.options["guidance_scale"] = "0.3";
	one.options["exaggeration"] = "0.5";
	SpeechSettings other;
	other.options["exaggeration"] = "0.5";
	other.options["guidance_scale"] = "0.3";
	CHECK( named( one ) == named( other ) );

	// Words that look like settings are not settings
	CHECK( tts::speech_cache_name( MODEL, TEXT + "|seed=7", CLIP, "en", 1.0f ) != named( seven ) );
}
