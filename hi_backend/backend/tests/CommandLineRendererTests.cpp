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

#if HI_RUN_UNIT_TESTS

namespace hise {

/** Unit tests for the command line rendering of exported standalone apps.

	Covers the argument parser, the preset lookup, the MIDI file conversion and an offline
	render of a sine synth. Loading a library is not covered, as it needs an exported player.
*/
class CommandLineRendererTest : public juce::UnitTest
{
public:

	CommandLineRendererTest() : UnitTest("Command Line Renderer Tests", "Command Line") {}

	void runTest() override
	{
		root = File::getSpecialLocation(File::tempDirectory).getNonexistentChildFile("hise_command_line_renderer", "");
		root.createDirectory();

		testCommands();
		testValidArguments();
		testInvalidArguments();
		testListArguments();
		testPresetLookup();
		testTempoMap();
		testTracksAreMerged();
		testDenseEvents();
		testInvalidMidiFiles();
		testRender();

		root.deleteRecursively();
	}

private:

	static constexpr int kTicksPerQuarter = 480;

	static MidiMessage at(MidiMessage m, double quarters)
	{
		m.setTimeStamp(quarters * kTicksPerQuarter);
		return m;
	}

	static MidiMessage tempo(double bpm)
	{
		return MidiMessage::tempoMetaEvent(roundToInt(60000000.0 / bpm));
	}

	File writeMidiFile(const String& name, const Array<MidiMessageSequence>& tracks)
	{
		MidiFile content;
		content.setTicksPerQuarterNote(kTicksPerQuarter);

		for (const auto& t : tracks)
			content.addTrack(t);

		auto f = root.getChildFile(name);
		f.deleteFile();

		FileOutputStream fos(f);
		content.writeTo(fos);
		return f;
	}

	void expectParseError(const StringArray& args, const String& expectedText)
	{
		CommandLineRenderOptions options;
		auto r = CommandLineRenderOptions::parse(args, root, options);

		expect(r.failed(), "Should fail: " + args.joinIntoString(" "));
		expect(r.getErrorMessage().contains(expectedText), "Wrong message: " + r.getErrorMessage());
	}

	/** Setup: Argument lists with and without a command
	 *  Scenario: The app checks which mode to start in
	 *  Expected: Only the exact flags start a command and the help is preferred over the other commands
	 */
	void testCommands()
	{
		beginTest("Command detection");

		using Command = CommandLineRenderOptions::Command;

		expect(CommandLineRenderOptions::getCommand({ "--render", "--midi", "a.mid" }) == Command::Render);
		expect(CommandLineRenderOptions::getCommand({ "--list-presets" }) == Command::ListPresets);
		expect(CommandLineRenderOptions::getCommand({ "--render", "--help" }) == Command::Help);
		expect(CommandLineRenderOptions::getCommand({ "-h" }) == Command::Help);
		expect(CommandLineRenderOptions::getCommand({}) == Command::None);
		expect(CommandLineRenderOptions::getCommand({ "song--render.mid" }) == Command::None);
	}

	/** Setup: Argument lists for listing the presets
	 *  Scenario: The list command is parsed with and without options
	 *  Expected: Only the library is accepted and no files are required
	 */
	void testListArguments()
	{
		beginTest("List arguments");

		CommandLineRenderOptions options;
		auto r = CommandLineRenderOptions::parse({ "--list-presets", "--library", "Bell and Bone" }, root, options);

		expect(r.wasOk(), r.getErrorMessage());
		expect(options.command == CommandLineRenderOptions::Command::ListPresets);
		expectEquals(options.library, String("Bell and Bone"));

		expect(CommandLineRenderOptions::parse({ "--list-presets" }, root, options).wasOk());

		expectParseError({ "--list-presets", "--library" }, "--library needs a value");
		expectParseError({ "--list-presets", "--render" }, "--render can't be used with --list-presets");
		expectParseError({ "--list-presets", "--preset", "Soft" }, "--preset can't be used with --list-presets");
	}

	/** Setup: A folder with a MIDI file
	 *  Scenario: The required and then all options are parsed
	 *  Expected: Defaults are used for missing options, relative paths use the working directory
	 */
	void testValidArguments()
	{
		beginTest("Valid arguments");

		auto midi = root.getChildFile("my song.mid");
		midi.replaceWithText("x");

		{
			CommandLineRenderOptions options;
			const StringArray args = { "--render", "--midi", "my song.mid", "--wav", "out.wav" };
			auto r = CommandLineRenderOptions::parse(args, root, options);

			expect(r.wasOk(), r.getErrorMessage());
			expect(options.midiFile == midi);
			expect(options.wavFile == root.getChildFile("out.wav"));
			expect(options.library.isEmpty());
			expect(options.preset.isEmpty());
			expectEquals(options.sampleRate, 44100.0);
			expectEquals(options.blockSize, 512);
			expectEquals(options.tailSeconds, 2.0);
		}

		{
			CommandLineRenderOptions options;
			const StringArray args = { "--render", "--library", "Bell and Bone", "--preset", "Trumpet",
									   "--midi", midi.getFullPathName(), "--wav", "out.wav", "--tail", "0.5",
									   "--sample-rate", "48000", "--block-size", "256" };
			auto r = CommandLineRenderOptions::parse(args, root, options);

			expect(r.wasOk(), r.getErrorMessage());
			expectEquals(options.library, String("Bell and Bone"));
			expectEquals(options.preset, String("Trumpet"));
			expectEquals(options.tailSeconds, 0.5);
			expectEquals(options.sampleRate, 48000.0);
			expectEquals(options.blockSize, 256);
		}
	}

	/** Setup: A folder with a MIDI file
	 *  Scenario: Arguments are missing, unknown, repeated or out of range
	 *  Expected: Each case fails with a message that names the problem
	 */
	void testInvalidArguments()
	{
		beginTest("Invalid arguments");

		root.getChildFile("a.mid").replaceWithText("x");

		const StringArray valid = { "--render", "--midi", "a.mid", "--wav", "a.wav" };

		auto with = [&](const StringArray& more)
		{
			auto args = valid;
			args.addArray(more);
			return args;
		};

		expectParseError({ "--render", "--wav", "a.wav" }, "--midi is missing");
		expectParseError({ "--render", "--midi", "a.mid" }, "--wav is missing");
		expectParseError({ "--render", "--midi", "--wav", "a.wav" }, "--midi needs a value");
		expectParseError({ "--render", "--midi", "missing.mid", "--wav", "a.wav" }, "can't be found");
		expectParseError({ "--render", "--midi", "a.mid", "--wav", "missing/a.wav" }, "can't be found");
		expectParseError({ "--render", "--midi", "a.mid", "--wav", "a.mid" }, "different files");
		expectParseError(with({ "--tail" }), "--tail needs a value");
		expectParseError(with({ "--wav", "b.wav" }), "more than once");
		expectParseError(with({ "--unknown", "1" }), "Unknown argument: --unknown");
		expectParseError(with({ "--tail", "abc" }), "--tail");
		expectParseError(with({ "--tail", "-1" }), "--tail");
		expectParseError(with({ "--tail", "1.2.3" }), "--tail");
		expectParseError(with({ "--sample-rate", "100" }), "--sample-rate");
		expectParseError(with({ "--block-size", "100" }), "--block-size");
		expectParseError(with({ "--block-size", "0" }), "--block-size");
		expectParseError(with({ "--block-size", "1048576" }), "--block-size");
	}

	/** Setup: Two banks that share a preset name
	 *  Scenario: Presets are looked up by name and by relative path, then listed
	 *  Expected: Unique names, paths and all listed entries are found, ambiguous and unknown names fail
	 */
	void testPresetLookup()
	{
		beginTest("Preset lookup");

		auto presets = root.getChildFile("UserPresets");

		for (auto p : { "Bank/A/Soft.preset", "Bank/A/Loud.preset", "Bank/B/Soft.preset" })
			presets.getChildFile(p).create();

		File f;

		expect(CommandLineRenderOptions::findPreset(presets, "loud", f).wasOk());
		expect(f == presets.getChildFile("Bank/A/Loud.preset"));

		expect(CommandLineRenderOptions::findPreset(presets, "Bank/B/Soft", f).wasOk());
		expect(f == presets.getChildFile("Bank/B/Soft.preset"));

		expect(CommandLineRenderOptions::findPreset(presets, "Bank/A/Soft.preset", f).wasOk());
		expect(f == presets.getChildFile("Bank/A/Soft.preset"));

		auto ambiguous = CommandLineRenderOptions::findPreset(presets, "Soft", f);
		expect(ambiguous.failed());
		expect(ambiguous.getErrorMessage().contains("Bank/A/Soft, Bank/B/Soft"), ambiguous.getErrorMessage());

		expect(CommandLineRenderOptions::findPreset(presets, "Nope", f).failed());

		auto paths = CommandLineRenderOptions::getPresetPaths(presets);
		expectEquals(paths.joinIntoString(", "), String("Bank/A/Loud, Bank/A/Soft, Bank/B/Soft"));

		for (const auto& p : paths)
			expect(CommandLineRenderOptions::findPreset(presets, p, f).wasOk(), p);

		expect(CommandLineRenderOptions::getPresetPaths(root.getChildFile("missing")).isEmpty());
	}

	/** Setup: A tempo track with 120 BPM that changes to 60 BPM after two quarters
	 *  Scenario: The file is converted to samples
	 *  Expected: The notes after the change are one second apart instead of half a second
	 */
	void testTempoMap()
	{
		beginTest("Tempo map");

		MidiMessageSequence tempoTrack, notes;
		tempoTrack.addEvent(at(tempo(120.0), 0.0));
		tempoTrack.addEvent(at(tempo(60.0), 2.0));

		for (int i = 0; i < 4; i++)
		{
			notes.addEvent(at(MidiMessage::noteOn(1, 60 + i, (uint8)100), i));
			notes.addEvent(at(MidiMessage::noteOff(1, 60 + i), i + 0.5));
		}

		MidiRenderSequence s;
		auto r = MidiRenderSequence::load(writeMidiFile("tempo.mid", { tempoTrack, notes }), 48000.0, s);

		expect(r.wasOk(), r.getErrorMessage());

		Array<int> noteOns;

		for (const auto& e : s.events)
		{
			if (e.isNoteOn())
				noteOns.add(e.getTimeStamp());
		}

		expect(noteOns == Array<int>({ 0, 24000, 48000, 96000 }), "Wrong note positions");
		expectWithinAbsoluteError(s.getTempoAt(0), 120.0, 0.01);
		expectWithinAbsoluteError(s.getTempoAt(47999), 120.0, 0.01);
		expectWithinAbsoluteError(s.getTempoAt(48000), 60.0, 0.01);
		expect(s.numSamples >= 120000, "The length must include the last note off");
	}

	/** Setup: Two note tracks on different channels and no tempo event
	 *  Scenario: The file is converted to samples
	 *  Expected: The events are sorted by time and keep their channel, the tempo defaults to 120 BPM
	 */
	void testTracksAreMerged()
	{
		beginTest("Multiple tracks");

		MidiMessageSequence a, b;
		a.addEvent(at(MidiMessage::noteOn(1, 60, (uint8)100), 0.0));
		a.addEvent(at(MidiMessage::noteOff(1, 60), 2.0));
		b.addEvent(at(MidiMessage::controllerEvent(5, 1, 64), 0.5));
		b.addEvent(at(MidiMessage::noteOn(5, 72, (uint8)100), 1.0));
		b.addEvent(at(MidiMessage::noteOff(5, 72), 1.5));

		MidiRenderSequence s;
		auto r = MidiRenderSequence::load(writeMidiFile("tracks.mid", { a, b }), 48000.0, s);

		expect(r.wasOk(), r.getErrorMessage());
		expectEquals(s.events.size(), 5);
		expectEquals(s.getTempoAt(0), 120.0);

		for (int i = 1; i < s.events.size(); i++)
			expect(s.events[i - 1].getTimeStamp() <= s.events[i].getTimeStamp(), "Events are not sorted");

		expect(s.events[1].isController());
		expectEquals((int)s.events[1].getChannel(), 5);
		expectEquals((int)s.events[2].getTimeStamp(), 24000);
	}

	/** Setup: 300 controllers and a note at the same position, followed by a later note
	 *  Scenario: The number of events per block is limited to 128
	 *  Expected: The excess events move to the next blocks in order, the later note stays in place
	 */
	void testDenseEvents()
	{
		beginTest("Dense events");

		MidiRenderSequence s;

		for (int i = 0; i < 300; i++)
			s.events.add(HiseEvent(HiseEvent::Type::Controller, (uint8)(i % 100), (uint8)(i % 128), 1));

		s.events.add(HiseEvent(HiseEvent::Type::NoteOn, 60, 100, 1));
		s.events.add(HiseEvent(HiseEvent::Type::NoteOff, 60, 0, 1));
		s.events.getReference(301).setTimeStamp(5000);

		s.limitEventsPerBlock(512, 128);

		expectEquals(s.events.size(), 302);
		expectEquals((int)s.events[127].getTimeStamp(), 0);
		expectEquals((int)s.events[128].getTimeStamp(), 512);
		expectEquals((int)s.events[256].getTimeStamp(), 1024);
		expectEquals((int)s.events[300].getTimeStamp(), 1024);
		expect(s.events[300].isNoteOn());
		expectEquals((int)s.events[301].getTimeStamp(), 5000);
	}

	/** Setup: A text file and a MIDI file without notes
	 *  Scenario: The files are loaded
	 *  Expected: Both fail with an error message
	 */
	void testInvalidMidiFiles()
	{
		beginTest("Invalid MIDI files");

		MidiRenderSequence s;

		auto text = root.getChildFile("text.mid");
		text.replaceWithText("This is not a MIDI file");
		expect(MidiRenderSequence::load(text, 44100.0, s).failed());

		MidiMessageSequence tempoTrack;
		tempoTrack.addEvent(at(tempo(100.0), 0.0));

		auto r = MidiRenderSequence::load(writeMidiFile("empty.mid", { tempoTrack }), 44100.0, s);
		expect(r.getErrorMessage().contains("no notes"), r.getErrorMessage());
	}

	/** Setup: A processor with a sine synth and a MIDI file that starts with a rest
	 *  Scenario: The file is rendered with a tail
	 *  Expected: The WAV file has the length of the MIDI file plus the tail, with silence before the
	 *            note, a signal during the note and the previous tempo setting restored
	 */
	void testRender()
	{
		beginTest("Render to WAV");

		ScopedValueSetter<bool> svs(MainController::unitTestMode, true);
		CompileExporter::setSkipAudioDriverInitialisation();

		ScopedPointer<StandaloneProcessor> sp = new StandaloneProcessor();
		ScopedPointer<MainController> mc = dynamic_cast<MainController*>(sp->createProcessor());

		{
			MainController::ScopedBadBabysitter threadSuspender(mc);

			auto bp = dynamic_cast<BackendProcessor*>(mc.get());

			AudioSampleBuffer ab(2, 512);
			MidiBuffer mb;

			bp->prepareToPlay(44100.0, 512);
			bp->processBlock(ab, mb);

			raw::Builder b(mc);
			b.create<SineSynth>(mc->getMainSynthChain());

			MidiMessageSequence notes;
			notes.addEvent(at(MidiMessage::noteOn(1, 69, (uint8)127), 1.0));
			notes.addEvent(at(MidiMessage::noteOff(1, 69), 2.0));

			CommandLineRenderOptions options;
			options.wavFile = root.getChildFile("out.wav");
			options.wavFile.replaceWithText("This will be replaced");
			options.tailSeconds = 0.5;

			MidiRenderSequence s;
			auto r = MidiRenderSequence::load(writeMidiFile("render.mid", { notes }), options.sampleRate, s);
			expect(r.wasOk(), r.getErrorMessage());

			auto gm = dynamic_cast<GlobalSettingManager*>(mc.get());
			auto previousTempo = gm->globalBPM;

			{
				MidiFileRenderer renderer(mc, s, options);

				auto timeout = Time::getMillisecondCounter() + 30000;

				// The renderer waits until the audio callback has suspended the processing
				while (!renderer.isFinished() && Time::getMillisecondCounter() < timeout)
				{
					ab.clear();
					bp->processBlock(ab, mb);
					Thread::sleep(5);
				}

				expect(renderer.isFinished(), "The renderer timed out");
				expect(renderer.getResult().wasOk(), renderer.getResult().getErrorMessage());
			}

			expectEquals(gm->globalBPM, previousTempo);

			WavAudioFormat format;
			auto stream = new FileInputStream(options.wavFile);
			std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(stream, true));

			expect(reader != nullptr, "The WAV file can't be read");

			if (reader != nullptr)
			{
				expectEquals(reader->sampleRate, 44100.0);
				expectEquals((int)reader->numChannels, 2);
				expectWithinAbsoluteError((int)reader->lengthInSamples, 66150, 2);

				AudioSampleBuffer content(2, (int)reader->lengthInSamples);
				reader->read(&content, 0, content.getNumSamples(), 0, true, true);

				expectEquals(content.getMagnitude(0, 22000), 0.0f, "The rest is not silent");
				expect(content.getMagnitude(23000, 20000) > 0.01f, "The note is silent");
			}
		}

		mc = nullptr;
		sp = nullptr;
	}

	File root;
};

static CommandLineRendererTest commandLineRendererTest;

} // namespace hise

#endif
