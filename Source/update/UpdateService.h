#pragma once

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include "UpdateCore.h"

namespace slitage::update
{
/** Looks for new versions of Slitage and installs one when the user asks for it.

    Every Slitage in a host shares one Service (juce::SharedResourcePointer). It does nothing until
    a Slitage window asks. Then it reads a small signed file from the project's GitHub releases, at
    most once a day and on a background thread. Downloading and installing only happen when the
    user clicks the update button. */
class Service : private juce::Thread
{
public:
    enum class State
    {
        notConfigured,   // no release feed or key built in: no update button at all
        idle,            // nothing newer is known
        available,       // a newer version can be installed
        downloading,
        installing,
        installed        // the newer version is installed; the host must be restarted to use it
    };

    struct Status
    {
        State state = State::idle;
        Release release;              // the newer version, when there is one
        float progress = 0.0f;        // 0..1 while downloading
        bool checking = false;
        int checksFinished = 0;       // lets a window notice that a check it started is done
        juce::String checkError;      // why the last check failed, empty if it worked
        int installsFinished = 0;
        juce::String installError;    // why the last install failed, empty if it worked
    };

    struct Config
    {
        juce::String feed;            // https://github.com/<owner>/<repo>/releases, or a file:// folder laid out the same way
        std::vector<std::uint8_t> publicKey;
        InstallTargets targets;
        juce::File settingsFile;
        juce::String currentVersion;

        /** The feed and key built into this version of Slitage, the current user's plug-in folders
            and ~/Library/Application Support/Kompass/Slitage/Updates.settings (next to the
            calibration's Settings.xml). */
        static Config standard();
    };

    Service();                        // with Config::standard()
    explicit Service (Config);
    ~Service() override;

    Status getStatus() const;
    const juce::String& getCurrentVersion() const noexcept     { return config.currentVersion; }

    bool isAutomaticCheckEnabled();
    void setAutomaticCheckEnabled (bool);

    /** Shows an update that was found earlier, without going online. */
    void showKnownUpdate();

    /** showKnownUpdate(), then checks online if automatic checks are on and the last check was
        more than a day ago. */
    void checkIfDue();

    /** Checks online right away (the "Check for updates..." menu item). */
    void checkNow();

    /** Downloads, verifies and installs the available version. */
    void installAvailable();

    /** The release page, for installing by hand if installing from the plug-in fails. */
    juce::String getReleasePage() const;

private:
    enum class Job { none, check, install };

    void run() override;
    void start (Job);
    void runCheck();
    void runInstall();
    void offer (const Release&, const juce::String& manifest);
    bool isInstalledOnDisk (const juce::String& version) const;
    bool download (const juce::String& address, juce::OutputStream&, juce::int64 maxBytes,
                   juce::int64 expectedBytes, juce::String& error);
    juce::PropertiesFile& settings();   // only with lock held

    const Config config;
    mutable juce::CriticalSection lock;
    Status status;
    Job pendingJob = Job::none;
    bool knownUpdateShown = false;
    std::unique_ptr<juce::PropertiesFile> settingsStore;

    juce::CriticalSection streamLock;
    juce::WebInputStream* activeStream = nullptr;   // so the destructor can cancel a download

    JUCE_DECLARE_NON_COPYABLE (Service)
};
} // namespace slitage::update
