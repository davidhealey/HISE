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

#if HISE_INCLUDE_COMMAND_LINE_RENDERER || HI_RUN_UNIT_TESTS

namespace hise { using namespace juce;

namespace CommandLineRenderHelpers
{
static bool parseNumber(const String& text, double min, double max, double& value)
{
	if (text.isEmpty() || !text.containsOnly("0123456789.") || !text.containsAnyOf("0123456789"))
		return false;

	if (text.indexOfChar('.') != text.lastIndexOfChar('.'))
		return false;

	value = text.getDoubleValue();
	return value >= min && value <= max;
}

static Array<File> getPresetFiles(const File& presetRoot)
{
	auto files = presetRoot.findChildFiles(File::findFiles, true, "*.preset");
	files.sort();
	return files;
}

static String getPresetPath(const File& presetRoot, const File& presetFile)
{
	return presetFile.getRelativePathFrom(presetRoot).replaceCharacter('\\', '/').dropLastCharacters(7);
}
}

CommandLineRenderOptions::Command CommandLineRenderOptions::getCommand(const StringArray& args)
{
	if (args.contains("--help") || args.contains("-h"))
		return Command::Help;

	if (args.contains("--list-presets"))
		return Command::ListPresets;

	if (args.contains("--render"))
		return Command::Render;

	return Command::None;
}

String CommandLineRenderOptions::getUsage(const String& appName)
{
	String s;

	s << "Usage: " << appName << " --render --midi FILE --wav FILE [OPTIONS]\n";
	s << "       " << appName << " --list-presets [--library NAME]\n";
	s << "       " << appName << " --help\n\n";
	s << "Commands:\n";
	s << "  --render            render a MIDI file to a WAV file without opening the interface\n";
	s << "  --list-presets      print the presets of the library, one per line\n";
	s << "  --help, -h          print this text\n\n";
	s << "Options:\n";
	s << "  --library NAME      the library to load, required if the app is a player for libraries\n";
	s << "  --preset NAME       the user preset to load, either its name or its path from --list-presets\n";
	s << "  --midi FILE         the MIDI file to render\n";
	s << "  --wav FILE          the output file, replaced if it exists\n";
	s << "  --tail SECONDS      the time to render after the end of the MIDI file (default 2)\n";
	s << "  --sample-rate HZ    the sample rate (default 44100)\n";
	s << "  --block-size SIZE   the processing block size in samples (default 512)\n";

	return s;
}

Result CommandLineRenderOptions::parse(const StringArray& args, const File& workingDirectory,
									   CommandLineRenderOptions& options)
{
	options.command = getCommand(args);

	const bool isList = options.command == Command::ListPresets;
	const String commandName = isList ? "--list-presets" : "--render";

	StringArray names = { "--library" };

	if (!isList)
		names.addArray({ "--preset", "--midi", "--wav", "--tail", "--sample-rate", "--block-size" });

	StringPairArray values(false);

	for (int i = 0; i < args.size(); i++)
	{
		auto name = args[i];

		if (name == commandName)
			continue;

		if (!names.contains(name))
			return Result::fail(isList ? (name + " can't be used with --list-presets") : ("Unknown argument: " + name));

		if (values.containsKey(name))
			return Result::fail(name + " is used more than once");

		if (i + 1 >= args.size() || args[i + 1].isEmpty() || args[i + 1].startsWith("--"))
			return Result::fail(name + " needs a value");

		values.set(name, args[++i]);
	}

	options.library = values["--library"];

	if (isList)
		return Result::ok();

	for (auto required : { "--midi", "--wav" })
	{
		if (!values.containsKey(required))
			return Result::fail(String(required) + " is missing");
	}

	options.preset = values["--preset"];
	options.midiFile = workingDirectory.getChildFile(values["--midi"]);
	options.wavFile = workingDirectory.getChildFile(values["--wav"]);

	if (!options.midiFile.existsAsFile())
		return Result::fail("The MIDI file " + options.midiFile.getFullPathName() + " can't be found");

	if (options.wavFile.isDirectory())
		return Result::fail(options.wavFile.getFullPathName() + " is a folder");

	if (options.wavFile == options.midiFile)
		return Result::fail("--midi and --wav must be different files");

	if (!options.wavFile.getParentDirectory().isDirectory())
		return Result::fail("The folder " + options.wavFile.getParentDirectory().getFullPathName() + " can't be found");

	if (values.containsKey("--tail"))
	{
		if (!CommandLineRenderHelpers::parseNumber(values["--tail"], 0.0, 3600.0, options.tailSeconds))
			return Result::fail("--tail must be a number between 0 and 3600");
	}

	if (values.containsKey("--sample-rate"))
	{
		if (!CommandLineRenderHelpers::parseNumber(values["--sample-rate"], 8000.0, 384000.0, options.sampleRate))
			return Result::fail("--sample-rate must be a number between 8000 and 384000");
	}

	if (values.containsKey("--block-size"))
	{
		const double max = (double)HISE_MAX_PROCESSING_BLOCKSIZE;
		double blockSize = 0.0;

		if (!CommandLineRenderHelpers::parseNumber(values["--block-size"], 16.0, max, blockSize) ||
			blockSize != std::floor(blockSize) || (int)blockSize % HISE_EVENT_RASTER != 0)
		{
			return Result::fail("--block-size must be a multiple of " + String(HISE_EVENT_RASTER) +
								" between 16 and " + String(HISE_MAX_PROCESSING_BLOCKSIZE));
		}

		options.blockSize = (int)blockSize;
	}

	return Result::ok();
}

Result CommandLineRenderOptions::findPreset(const File& presetRoot, const String& name, File& presetFile)
{
	auto cleanName = name.replaceCharacter('\\', '/');

	if (cleanName.endsWithIgnoreCase(".preset"))
		cleanName = cleanName.dropLastCharacters(7);

	Array<File> matches;
	StringArray matchingPaths;

	for (const auto& f : CommandLineRenderHelpers::getPresetFiles(presetRoot))
	{
		auto path = CommandLineRenderHelpers::getPresetPath(presetRoot, f);

		if (path.equalsIgnoreCase(cleanName))
		{
			presetFile = f;
			return Result::ok();
		}

		if (f.getFileNameWithoutExtension().equalsIgnoreCase(cleanName))
		{
			matches.add(f);
			matchingPaths.add(path);
		}
	}

	if (matches.isEmpty())
		return Result::fail("The preset " + name + " can't be found");

	if (matches.size() > 1)
	{
		return Result::fail("There is more than one preset called " + name + ". Use one of these: " +
							matchingPaths.joinIntoString(", "));
	}

	presetFile = matches.getFirst();
	return Result::ok();
}

StringArray CommandLineRenderOptions::getPresetPaths(const File& presetRoot)
{
	StringArray paths;

	for (const auto& f : CommandLineRenderHelpers::getPresetFiles(presetRoot))
		paths.add(CommandLineRenderHelpers::getPresetPath(presetRoot, f));

	return paths;
}

Result MidiRenderSequence::load(const File& midiFile, double sampleRate, MidiRenderSequence& sequence)
{
	FileInputStream fis(midiFile);
	MidiFile content;

	if (!fis.openedOk() || !content.readFrom(fis))
		return Result::fail(midiFile.getFullPathName() + " is not a valid MIDI file");

	content.convertTimestampTicksToSeconds();

	auto lengthInSamples = std::ceil(content.getLastTimestamp() * sampleRate);

	// Leaves headroom for the longest tail, as the renderer uses 32 bit sample positions
	if (lengthInSamples > (double)(std::numeric_limits<int>::max() / 4))
		return Result::fail(midiFile.getFullPathName() + " is too long");

	sequence.events.clear();
	sequence.tempoChanges.clear();
	sequence.numSamples = (int)lengthInSamples;

	MidiMessageSequence allTracks;

	for (int i = 0; i < content.getNumTracks(); i++)
		allTracks.addSequence(*content.getTrack(i), 0.0);

	bool hasNotes = false;

	for (auto e : allTracks)
	{
		auto position = roundToInt(e->message.getTimeStamp() * sampleRate);

		if (e->message.isTempoMetaEvent())
		{
			auto secondsPerQuarter = e->message.getTempoSecondsPerQuarterNote();

			if (secondsPerQuarter > 0.0)
				sequence.tempoChanges.add({ position, 60.0 / secondsPerQuarter });

			continue;
		}

		if (e->message.isMetaEvent() || e->message.isSysEx())
			continue;

		HiseEvent event(e->message);

		if (event.isEmpty())
			continue;

		event.setTimeStamp(position);
		sequence.events.add(event);
		hasNotes |= event.isNoteOn();
	}

	if (!hasNotes)
		return Result::fail(midiFile.getFullPathName() + " contains no notes");

	return Result::ok();
}

double MidiRenderSequence::getTempoAt(int samplePosition) const
{
	// The default tempo of a MIDI file without a tempo event
	double bpm = 120.0;

	for (const auto& t : tempoChanges)
	{
		if (t.samplePosition > samplePosition)
			break;

		bpm = t.bpm;
	}

	return bpm;
}

void MidiRenderSequence::limitEventsPerBlock(int blockSize, int maxEventsPerBlock)
{
	int currentBlock = -1;
	int numInBlock = 0;

	for (auto& e : events)
	{
		auto block = jmax(currentBlock, (int)e.getTimeStamp() / blockSize);

		if (block == currentBlock && numInBlock == maxEventsPerBlock)
			block++;

		if (block != currentBlock)
		{
			currentBlock = block;
			numInBlock = 0;
		}

		e.setTimeStamp(jmax((int)e.getTimeStamp(), block * blockSize));
		numInBlock++;
	}
}

MidiFileRenderer::MidiFileRenderer(MainController* mc, const MidiRenderSequence& sequence_,
								   const CommandLineRenderOptions& options):
	AudioRendererBase(mc),
	settings(*dynamic_cast<GlobalSettingManager*>(mc)),
	sequence(sequence_),
	targetFile(options.wavFile),
	sampleRate(options.sampleRate),
	previousTempo(settings.globalBPM),
	result(Result::ok())
{
	// Event buffers drop everything above their size, so leave some room for events from scripts
	sequence.limitEventsPerBlock(options.blockSize, HISE_EVENT_BUFFER_SIZE / 2);

	for (const auto& e : sequence.events)
	{
		if (eventBuffers.isEmpty() || eventBuffers.getLast()->getNumUsed() == HISE_EVENT_BUFFER_SIZE)
			eventBuffers.add(new HiseEventBuffer());

		eventBuffers.getLast()->addEvent(e);
	}

	sendArtificialTransportMessages = true;

	auto totalLength = sequence.numSamples + roundToInt(options.tailSeconds * sampleRate);
	numTailSamples = jmax(0, totalLength - (int)sequence.events.getLast().getTimeStamp());

	initAfterFillingEventBuffer();
}

MidiFileRenderer::~MidiFileRenderer()
{
	stopThread(1000);
	settings.globalBPM = previousTempo;
}

void MidiFileRenderer::prepareChunk(int startSample)
{
	// The export ignores the host tempo, so the tempo map has to replace the internal one
	settings.globalBPM = sequence.getTempoAt(startSample);
}

void MidiFileRenderer::callUpdateCallback(bool isFinished, double /*progress*/)
{
	if (!isFinished)
		return;

	result = writeFile();
	finished.store(true);
}

Result MidiFileRenderer::writeFile() const
{
	const int numChannels = jmin(2, channels.size());
	const int numSamples = channels.isEmpty() ? 0 : channels.getFirst()->size;

	if (numSamples == 0)
		return Result::fail("There is nothing to render");

	// Keeps an existing file until the new one is complete
	TemporaryFile tempFile(targetFile);

	{
		auto fos = std::make_unique<FileOutputStream>(tempFile.getFile());

		if (!fos->openedOk())
			return Result::fail("Can't write to " + targetFile.getFullPathName());

		WavAudioFormat format;
		std::unique_ptr<AudioFormatWriter> writer(format.createWriterFor(fos.get(), sampleRate,
																		 (unsigned int)numChannels, 24, {}, 0));

		if (writer == nullptr)
			return Result::fail("Can't create a WAV file with a sample rate of " + String(sampleRate));

		fos.release();

		const float* data[2] = { nullptr, nullptr };

		for (int i = 0; i < numChannels; i++)
			data[i] = channels[i]->buffer.getReadPointer(0);

		if (!writer->writeFromFloatArrays(data, numChannels, numSamples))
			return Result::fail("Error writing " + targetFile.getFullPathName());
	}

	if (!tempFile.overwriteTargetFileWithTemporary())
		return Result::fail("Can't write to " + targetFile.getFullPathName());

	return Result::ok();
}

} // namespace hise

#endif
