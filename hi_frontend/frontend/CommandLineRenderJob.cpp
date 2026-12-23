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

#if HISE_INCLUDE_COMMAND_LINE_RENDERER

namespace hise { using namespace juce;

class CommandLineRenderJob::SilentAudioThread : public Thread
{
public:

	SilentAudioThread(AudioProcessor& processor_, double sampleRate, int blockSize):
		Thread("Silent Audio Thread"),
		processor(processor_),
		buffer(HISE_NUM_STANDALONE_OUTPUTS, blockSize),
		milliSecondsPerBlock(jmax(1, roundToInt(1000.0 * (double)blockSize / sampleRate)))
	{
		startThread(8);
	}

	~SilentAudioThread() override
	{
		stopThread(5000);
	}

	void run() override
	{
		MidiBuffer noEvents;

		while (!threadShouldExit())
		{
			{
				// This replaces the host, so it has to use the same lock as the AudioProcessorPlayer
				const ScopedLock sl(processor.getCallbackLock());

				buffer.clear();

				if (!processor.isSuspended())
					processor.processBlock(buffer, noEvents);
			}

			wait(milliSecondsPerBlock);
		}
	}

private:

	AudioProcessor& processor;
	AudioSampleBuffer buffer;
	const int milliSecondsPerBlock;
};

CommandLineRenderJob::CommandLineRenderJob(const CommandLineRenderOptions& options_):
	options(options_)
{
	if (options.command == CommandLineRenderOptions::Command::Render)
	{
		// Checked before loading a library, which can take a while
		auto midiResult = MidiRenderSequence::load(options.midiFile, options.sampleRate, sequence);

		if (midiResult.failed())
		{
			quitWithError(midiResult.getErrorMessage());
			return;
		}
	}

	PresetHandler::setPrintMessages(true);

	processor = std::make_unique<StandaloneProcessor>(StandaloneProcessor::DeviceMode::NoDevice);

	getMainController()->getExpansionHandler().addListener(this);
	getMainController()->addOverlayListener(this);

	auto ap = processor->getCurrentProcessor();

	ap->setPlayConfigDetails(0, HISE_NUM_STANDALONE_OUTPUTS, options.sampleRate, options.blockSize);
	ap->prepareToPlay(options.sampleRate, options.blockSize);

	startTimer(50);
}

CommandLineRenderJob::~CommandLineRenderJob()
{
	stopTimer();

	renderer = nullptr;
	audioThread = nullptr;

	if (processor != nullptr)
	{
		getMainController()->removeOverlayListener(this);
		getMainController()->getExpansionHandler().removeListener(this);
	}

	processor = nullptr;
}

void CommandLineRenderJob::quitWithError(const String& message)
{
	std::cerr << "Error: " << message << std::endl;

	JUCEApplication::getInstance()->setApplicationReturnValue(1);
	JUCEApplication::quit();
}

MainController* CommandLineRenderJob::getMainController()
{
	return dynamic_cast<MainController*>(processor->getCurrentProcessor());
}

void CommandLineRenderJob::logMessage(const String& message, bool /*isCritical*/)
{
	// Other broken libraries are reported until the requested one is loaded
	if (nextStep.load() != Step::LoadLibrary)
		addError(message);
}

void CommandLineRenderJob::overlayMessageSent(int state, const String& message)
{
	if (state == OverlayMessageBroadcaster::CustomInformation)
		return;

	if (message.isNotEmpty())
		addError(message);
	else
		addError(getMainController()->getOverlayTextMessage((OverlayMessageBroadcaster::State)state));
}

void CommandLineRenderJob::addError(const String& message)
{
	ScopedLock sl(errorLock);
	errors.add(message);
}

bool CommandLineRenderJob::isLoading()
{
	auto mc = getMainController();

	if (mc->getSampleManager().isPreloading() || mc->getJavascriptThreadPool().isBusy())
		return true;

	return audioThread != nullptr && !mc->getKillStateHandler().isAudioRunning();
}

void CommandLineRenderJob::timerCallback()
{
	String errorMessage;

	{
		ScopedLock sl(errorLock);
		errorMessage = errors.joinIntoString("\n");
	}

	if (errorMessage.isNotEmpty())
	{
		stopTimer();
		quitWithError(errorMessage);
		return;
	}

	if (nextStep != Step::WaitForRenderer)
	{
		// A script can start another loading job from an async callback, so make sure it has settled
		numIdleCallbacks = isLoading() ? 0 : (numIdleCallbacks + 1);

		if (nextStep == Step::StartRendering && Time::getMillisecondCounter() - audioStartTime > 10000)
		{
			stopTimer();
			quitWithError("The audio engine did not start. Check that the product is activated.");
			return;
		}

		if (numIdleCallbacks < 5)
			return;

		numIdleCallbacks = 0;
	}

	auto r = performStep();

	if (r.failed())
	{
		stopTimer();
		quitWithError(r.getErrorMessage());
	}
	else if (nextStep == Step::Done)
	{
		stopTimer();
		JUCEApplication::quit();
	}
}

Result CommandLineRenderJob::performStep()
{
	switch (nextStep)
	{
	case Step::LoadLibrary:
		nextStep = Step::LoadPreset;
		return loadLibrary();
	case Step::LoadPreset:
		// A library extracts its presets when it is loaded for the first time, so they can't be listed earlier
		if (options.command == CommandLineRenderOptions::Command::ListPresets)
		{
			nextStep = Step::Done;
			listPresets();
			return Result::ok();
		}

		nextStep = Step::StartAudio;
		return loadPreset();
	case Step::StartAudio:
		nextStep = Step::StartRendering;
		startAudio();
		return Result::ok();
	case Step::StartRendering:
		nextStep = Step::WaitForRenderer;
		startRendering();
		return Result::ok();
	case Step::WaitForRenderer:
		if (!renderer->isFinished())
			return Result::ok();

		nextStep = Step::Done;

		if (renderer->getResult().wasOk())
			std::cout << "Rendered " << options.wavFile.getFullPathName() << std::endl;

		return renderer->getResult();
	case Step::Done:
	default:
		return Result::ok();
	}
}

Result CommandLineRenderJob::loadLibrary()
{
	auto& handler = getMainController()->getExpansionHandler();

	StringArray names;

	for (int i = 0; i < handler.getNumExpansions(); i++)
	{
		auto e = handler.getExpansion(i);
		auto name = e->getProperty(ExpansionIds::Name);

		if (options.library.isNotEmpty() && name.equalsIgnoreCase(options.library))
		{
			handler.setCurrentExpansion(e, sendNotificationSync);
			return Result::ok();
		}

		names.add(name);
	}

	auto available = names.isEmpty() ? String("There are no installed libraries.")
									 : ("Installed libraries: " + names.joinIntoString(", "));

	if (options.library.isNotEmpty())
		return Result::fail("The library " + options.library + " can't be found. " + available);

	// A player for full expansions makes no sound on its own
	if (FullInstrumentExpansion::isEnabled(getMainController()))
		return Result::fail("--library is missing. " + available);

	return Result::ok();
}

File CommandLineRenderJob::getPresetRoot()
{
	if (auto e = getMainController()->getExpansionHandler().getCurrentExpansion())
		return e->getSubDirectory(FileHandlerBase::UserPresets);

	return FrontendHandler::getUserPresetDirectory();
}

void CommandLineRenderJob::listPresets()
{
	auto paths = CommandLineRenderOptions::getPresetPaths(getPresetRoot());

	for (const auto& p : paths)
		std::cout << p << std::endl;

	if (paths.isEmpty())
		std::cerr << "There are no presets." << std::endl;
}

Result CommandLineRenderJob::loadPreset()
{
	if (options.preset.isEmpty())
		return Result::ok();

	File presetFile;
	auto r = CommandLineRenderOptions::findPreset(getPresetRoot(), options.preset, presetFile);

	if (r.failed())
		return r;

	auto xml = XmlDocument::parse(presetFile);

	if (xml == nullptr || !xml->hasTagName("Preset"))
		return Result::fail("The preset " + presetFile.getFullPathName() + " can't be read");

	auto& presetHandler = getMainController()->getUserPresetHandler();
	presetHandler.loadUserPreset(presetFile, false);

	// A script can reject a preset without an error message
	if (presetHandler.getCurrentlyLoadedFile() != presetFile)
		return Result::fail("The preset " + options.preset + " was rejected by the library");

	return Result::ok();
}

void CommandLineRenderJob::startAudio()
{
	audioStartTime = Time::getMillisecondCounter();
	audioThread = std::make_unique<SilentAudioThread>(*processor->getCurrentProcessor(),
													  options.sampleRate, options.blockSize);
}

void CommandLineRenderJob::startRendering()
{
	renderer = std::make_unique<MidiFileRenderer>(getMainController(), sequence, options);
}

} // namespace hise

#endif
