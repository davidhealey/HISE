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

#ifndef COMMANDLINERENDERJOB_H_INCLUDED
#define COMMANDLINERENDERJOB_H_INCLUDED

#if HISE_INCLUDE_COMMAND_LINE_RENDERER

namespace hise { using namespace juce;

/** Loads the plugin without an interface or audio device, renders a MIDI file or lists the presets and quits the app.

	The audio callback starts after everything is loaded. Until then the KillStateHandler executes all
	loading functions directly on the message thread, so it can't access modules or script components
	that are being deleted by the loading thread.
*/
class CommandLineRenderJob : public Timer,
							 public ExpansionHandler::Listener,
							 public OverlayMessageBroadcaster::Listener
{
public:

	CommandLineRenderJob(const CommandLineRenderOptions& options);
	~CommandLineRenderJob() override;

	/** Prints the message and quits the app with a non-zero exit code. */
	static void quitWithError(const String& message);

private:

	/** Calls the audio callback with silence, as the renderer waits until the callback has suspended the processing. */
	class SilentAudioThread;

	enum class Step
	{
		LoadLibrary,
		LoadPreset,
		StartAudio,
		StartRendering,
		WaitForRenderer,
		Done
	};

	void timerCallback() override;

	/** Called on the thread that causes the error. */
	void logMessage(const String& message, bool isCritical) override;

	/** Called on the message thread. */
	void overlayMessageSent(int state, const String& message) override;

	Result performStep();
	Result loadLibrary();
	Result loadPreset();
	void listPresets();
	void startAudio();
	void startRendering();

	bool isLoading();
	void addError(const String& message);

	MainController* getMainController();

	/** The preset folder of the current library or of the app itself. */
	File getPresetRoot();

	const CommandLineRenderOptions options;

	MidiRenderSequence sequence;

	std::unique_ptr<StandaloneProcessor> processor;
	std::unique_ptr<SilentAudioThread> audioThread;
	std::unique_ptr<MidiFileRenderer> renderer;

	std::atomic<Step> nextStep { Step::LoadLibrary };
	uint32 audioStartTime = 0;
	int numIdleCallbacks = 0;

	CriticalSection errorLock;
	StringArray errors;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CommandLineRenderJob)
};

} // namespace hise

#endif

#endif  // COMMANDLINERENDERJOB_H_INCLUDED
