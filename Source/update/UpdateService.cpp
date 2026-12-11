#include "UpdateService.h"

#include "UpdateConfig.h"
#include "UpdateKey.h"

namespace slitage::update
{
namespace
{
    constexpr juce::int64 hourMs = 60 * 60 * 1000;
    constexpr juce::int64 dayMs = 24 * hourMs;
    constexpr int maxManifestBytes = 256 * 1024;
}

Service::Config Service::Config::standard()
{
    Config c;
    c.feed = juce::String (releaseFeed).trim().trimCharactersAtEnd ("/");
    c.publicKey.assign (releaseKey.begin(), releaseKey.end());
    c.targets = InstallTargets::forCurrentUser();
    c.settingsFile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                         .getChildFile ("Application Support/Kompass/Slitage/Updates.settings");
    c.currentVersion = SLITAGE_VERSION_STRING;
    return c;
}

Service::Service() : Service (Config::standard()) {}

Service::Service (Config c)
    : juce::Thread ("Slitage updates"),
      config (std::move (c))
{
    if (config.feed.isEmpty() || config.publicKey.size() != 65)
        status.state = State::notConfigured;
}

Service::~Service()
{
    signalThreadShouldExit();

    {
        const juce::ScopedLock sl (streamLock);

        if (activeStream != nullptr)
            activeStream->cancel();
    }

    notify();
    stopThread (10000);
}

Service::Status Service::getStatus() const
{
    const juce::ScopedLock sl (lock);
    return status;
}

juce::String Service::getReleasePage() const
{
    const juce::ScopedLock sl (lock);
    return status.release.tag.isNotEmpty() ? config.feed + "/tag/" + status.release.tag : config.feed + "/latest";
}

juce::PropertiesFile& Service::settings()
{
    if (settingsStore == nullptr)
    {
        juce::PropertiesFile::Options options;
        options.storageFormat = juce::PropertiesFile::storeAsXML;
        options.millisecondsBeforeSaving = -1;   // saved explicitly, from whichever thread changed it
        config.settingsFile.getParentDirectory().createDirectory();
        settingsStore = std::make_unique<juce::PropertiesFile> (config.settingsFile, options);
    }

    return *settingsStore;
}

bool Service::isAutomaticCheckEnabled()
{
    const juce::ScopedLock sl (lock);
    return status.state != State::notConfigured && settings().getBoolValue ("automaticCheck", true);
}

void Service::setAutomaticCheckEnabled (bool shouldCheck)
{
    const juce::ScopedLock sl (lock);

    if (status.state == State::notConfigured)
        return;

    settings().setValue ("automaticCheck", shouldCheck);
    settings().saveIfNeeded();
}

//==============================================================================
void Service::showKnownUpdate()
{
    juce::String manifest;

    {
        const juce::ScopedLock sl (lock);

        if (status.state == State::notConfigured || std::exchange (knownUpdateShown, true))
            return;

        manifest = settings().getValue ("knownUpdate");
    }

    if (manifest.isEmpty())
        return;

    juce::String error;

    if (const auto release = parseManifest (manifest, config.publicKey, error);
        release.has_value() && isNewerVersion (release->version, config.currentVersion))
        offer (*release, manifest);
}

void Service::checkIfDue()
{
    showKnownUpdate();
    juce::int64 lastCheck = 0;

    {
        const juce::ScopedLock sl (lock);

        if (status.state == State::notConfigured || ! settings().getBoolValue ("automaticCheck", true))
            return;

        lastCheck = settings().getValue ("lastCheck").getLargeIntValue();
    }

    if (juce::Time::currentTimeMillis() - lastCheck >= dayMs)
        start (Job::check);
}

void Service::checkNow()            { start (Job::check); }
void Service::installAvailable()    { start (Job::install); }

void Service::start (Job job)
{
    {
        const juce::ScopedLock sl (lock);

        if (status.state == State::notConfigured || (job == Job::install && status.state != State::available))
            return;

        if (pendingJob != Job::install)   // a waiting install is never replaced by a check
            pendingJob = job;
    }

    if (! isThreadRunning())
        startThread (juce::Thread::Priority::background);

    notify();
}

void Service::run()
{
    while (! threadShouldExit())
    {
        Job job = Job::none;

        {
            const juce::ScopedLock sl (lock);
            job = std::exchange (pendingJob, Job::none);
        }

        switch (job)
        {
            case Job::check:    runCheck(); break;
            case Job::install:  runInstall(); break;
            case Job::none:     wait (-1); break;
        }
    }
}

//==============================================================================
void Service::runCheck()
{
    {
        const juce::ScopedLock sl (lock);
        status.checking = true;
    }

    juce::String error, manifest;
    std::optional<Release> release;
    juce::MemoryOutputStream received;

    if (download (config.feed + "/latest/download/slitage-update.json", received, maxManifestBytes, 0, error))
    {
        manifest = received.toUTF8();
        release = parseManifest (manifest, config.publicKey, error);
    }

    const bool newer = release.has_value() && isNewerVersion (release->version, config.currentVersion);

    if (newer)
        offer (*release, manifest);

    const juce::ScopedLock sl (lock);
    const auto now = juce::Time::currentTimeMillis();

    // After a failed check (no internet, say), try again in an hour rather than in a day
    settings().setValue ("lastCheck", error.isEmpty() ? now : now - dayMs + hourMs);

    if (release.has_value() && ! newer)
    {
        settings().removeValue ("knownUpdate");

        if (status.state == State::available)
            status.state = State::idle;
    }

    settings().saveIfNeeded();
    status.checking = false;
    status.checkError = error;
    ++status.checksFinished;
}

void Service::offer (const Release& release, const juce::String& manifest)
{
    const bool installed = isInstalledOnDisk (release.version);
    const juce::ScopedLock sl (lock);

    if (status.state == State::downloading || status.state == State::installing)
        return;

    status.release = release;
    status.state = installed ? State::installed : State::available;

    if (installed)
        settings().removeValue ("knownUpdate");
    else
        settings().setValue ("knownUpdate", manifest);

    settings().saveIfNeeded();
}

bool Service::isInstalledOnDisk (const juce::String& version) const
{
    for (const auto& bundle : { config.targets.auFolder.getChildFile ("Slitage.component"),
                                config.targets.vst3Folder.getChildFile ("Slitage.vst3") })
    {
        const auto installed = bundleVersion (bundle);

        if (installed.isEmpty() || isNewerVersion (version, installed))
            return false;
    }

    return true;
}

void Service::runInstall()
{
    Release release;

    {
        const juce::ScopedLock sl (lock);

        if (status.state != State::available)
            return;

        release = status.release;
        status.state = State::downloading;
        status.progress = 0.0f;
    }

    juce::String error;
    bool ok = false;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("Slitage-update-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
    const auto zip = folder.getChildFile (release.file);

    if (juce::SystemStats::getEnvironmentVariable ("APP_SANDBOX_CONTAINER_ID", {}).isNotEmpty())
    {
        error = "This program does not let plug-ins install updates.";
    }
    else if (! folder.createDirectory().wasOk())
    {
        error = "Could not create a folder for the download.";
    }
    else
    {
        {
            juce::FileOutputStream out (zip);

            if (! out.openedOk())
                error = "Could not save the download.";
            else
                ok = download (config.feed + "/download/" + release.tag + "/" + release.file, out,
                               maxReleaseBytes, release.size, error);
        }

        if (ok && sha256OfFile (zip) != release.sha256)
        {
            ok = false;
            error = "The download was damaged (its checksum does not match). Please try again.";
        }

        if (ok)
        {
            {
                const juce::ScopedLock sl (lock);
                status.state = State::installing;
            }

            ok = installFromZip (zip, release, config.targets, error);
        }
    }

    folder.deleteRecursively();

    const juce::ScopedLock sl (lock);
    status.state = ok ? State::installed : State::available;
    status.progress = 0.0f;
    status.installError = ok ? juce::String() : (error.isNotEmpty() ? error : juce::String ("The update could not be installed."));
    ++status.installsFinished;

    if (ok)
    {
        settings().removeValue ("knownUpdate");
        settings().saveIfNeeded();
    }
}

bool Service::download (const juce::String& address, juce::OutputStream& out, juce::int64 maxBytes,
                        juce::int64 expectedBytes, juce::String& error)
{
    const juce::URL url (address);
    std::unique_ptr<juce::InputStream> in;
    juce::WebInputStream* web = nullptr;

    if (url.isLocalFile())
    {
        in = url.getLocalFile().createInputStream();

        if (in == nullptr)
        {
            error = "Nothing has been published there yet.";
            return false;
        }
    }
    else if (address.startsWithIgnoreCase ("https://"))
    {
        auto stream = std::make_unique<juce::WebInputStream> (url, false);
        stream->withConnectionTimeout (15000).withNumRedirectsToFollow (10)
               .withExtraHeaders (requestHeaders (config.currentVersion));
        web = stream.get();

        {
            const juce::ScopedLock sl (streamLock);

            if (threadShouldExit())
                return false;

            activeStream = web;
        }

        const bool connected = web->connect (nullptr);
        const int code = connected ? web->getStatusCode() : 0;

        if (! connected || code != 200)
        {
            {
                const juce::ScopedLock sl (streamLock);
                activeStream = nullptr;
            }

            if (code == 404)
                error = "Nothing has been published there yet.";
            else if (code > 0)
                error = "The update server answered with error " + juce::String (code) + ".";
            else
                error = "Could not reach the update server. Check the internet connection.";

            return false;
        }

        in = std::move (stream);
    }
    else
    {
        error = "Updates are only downloaded over https.";
        return false;
    }

    const auto total = expectedBytes > 0 ? expectedBytes : in->getTotalLength();
    constexpr int chunk = 1 << 16;
    juce::HeapBlock<char> buffer (chunk);
    juce::int64 received = 0;
    bool ok = true;

    for (;;)
    {
        if (threadShouldExit())
        {
            ok = false;
            error = "Cancelled.";
            break;
        }

        const int bytes = in->read (buffer.get(), chunk);

        if (bytes <= 0)
            break;

        received += bytes;

        if (received > maxBytes)
        {
            ok = false;
            error = "The download is larger than expected.";
            break;
        }

        if (! out.write (buffer.get(), static_cast<size_t> (bytes)))
        {
            ok = false;
            error = "Could not save the download.";
            break;
        }

        if (total > 0)
        {
            const juce::ScopedLock sl (lock);
            status.progress = juce::jlimit (0.0f, 1.0f, static_cast<float> (received) / static_cast<float> (total));
        }
    }

    if (web != nullptr)
    {
        if (ok && web->isError())
        {
            ok = false;
            error = "The download was interrupted.";
        }

        const juce::ScopedLock sl (streamLock);
        activeStream = nullptr;
    }

    if (ok && expectedBytes > 0 && received != expectedBytes)
    {
        ok = false;
        error = "The download was interrupted.";
    }

    return ok;
}
} // namespace slitage::update
