#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>

// How speech is to be made: what the model is asked for besides the words.
struct SpeechSettings
{
	std::map<std::string, std::string> options; // by the model's own names, the values as text, written the same way whatever the script wrote
	std::optional<uint32_t> seed;               // the take: without one, each time speech is made it comes out differently
};

// A narrator, from a script's `voices` section: the reference clip to speak like, and the settings to speak with.
//
//     voices::
//       narrator: "chatterbox/clip.wav"          # the clip alone
//       teacher::                                # or with settings
//         clip: "chatterbox/other.wav"
//         guidance_scale: 0.3
//         seed: 42
struct Voice
{
	std::string clip;
	SpeechSettings settings;
};
