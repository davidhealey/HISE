/*  ===========================================================================
*
*   This file is part of HISE.
*   Copyright 2016 Christoph Hart
*
*   HISE is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   HISE is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with HISE.  If not, see <http://www.gnu.org/licenses/>.
*
*   Commercial licenses for using HISE in an closed source project are
*   available on request. Please visit the project's website to get more
*   information about commercial licensing:
*
*   http://www.hise.audio/
*
*   HISE is based on the JUCE library,
*   which must be separately licensed for closed source applications:
*
*   http://www.juce.com
*
*   ===========================================================================
*/

#ifndef COMMANDLINERENDERER_H_INCLUDED
#define COMMANDLINERENDERER_H_INCLUDED

#if HISE_INCLUDE_COMMAND_LINE_RENDERER || HI_RUN_UNIT_TESTS

namespace hise { using namespace juce;

/** The options for using an exported standalone app from the command line. */
struct CommandLineRenderOptions
{
	enum class Command
	{
		None, ///< opens the interface
		Help,
		ListPresets,
		Render
	};

	/** Checks whether the app should run a command instead of opening its interface. */
	static Command getCommand(const StringArray& args);

	/** Parses and validates the arguments. Relative paths are resolved against the working directory. */
	static Result parse(const StringArray& args, const File& workingDirectory, CommandLineRenderOptions& options);

	static String getUsage(const String& appName);

	/** Finds a preset by its name or by its path relative to the root folder. */
	static Result findPreset(const File& presetRoot, const String& name, File& presetFile);

	/** Returns the sorted paths of all presets relative to the root folder, in the format that findPreset() accepts. */
	static StringArray getPresetPaths(const File& presetRoot);

	Command command = Command::Render;
	String library;
	String preset;
	File midiFile;
	File wavFile;
	double sampleRate = 44100.0;
	int blockSize = 512;
	double tailSeconds = 2.0;
};

/** The content of a MIDI file, converted to sample positions using the tempo map of the file. */
struct MidiRenderSequence
{
	struct TempoChange
	{
		int samplePosition;
		double bpm;
	};

	static Result load(const File& midiFile, double sampleRate, MidiRenderSequence& sequence);

	double getTempoAt(int samplePosition) const;

	/** Moves events to the next block if there are too many in one block. Keeps their order. */
	void limitEventsPerBlock(int blockSize, int maxEventsPerBlock);

	Array<HiseEvent> events;
	Array<TempoChange> tempoChanges;
	int numSamples = 0;
};

/** Renders a sequence offline and writes the first stereo pair as WAV file. */
class MidiFileRenderer : public AudioRendererBase
{
public:

	MidiFileRenderer(MainController* mc, const MidiRenderSequence& sequence, const CommandLineRenderOptions& options);
	~MidiFileRenderer() override;

	bool isFinished() const noexcept { return finished.load(); }

	/** Only valid after isFinished() returned true. */
	Result getResult() const { return result; }

private:

	void callUpdateCallback(bool isFinished, double progress) override;
	void prepareChunk(int startSample) override;

	Result writeFile() const;

	GlobalSettingManager& settings;
	MidiRenderSequence sequence;
	const File targetFile;
	const double sampleRate;

	double previousTempo;

	Result result;
	std::atomic<bool> finished { false };

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MidiFileRenderer)
};

} // namespace hise

#endif

#endif  // COMMANDLINERENDERER_H_INCLUDED
