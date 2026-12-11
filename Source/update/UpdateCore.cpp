#include <CommonCrypto/CommonDigest.h>
#include <Security/Security.h>
#include <sys/xattr.h>

#include "UpdateCore.h"

namespace slitage::update
{
namespace
{
    /** Releases a Core Foundation object when it goes out of scope. */
    template <typename Ref>
    class CFOwned
    {
    public:
        explicit CFOwned (Ref r) noexcept : ref (r) {}
        ~CFOwned()                          { if (ref != nullptr) CFRelease (ref); }
        CFOwned (const CFOwned&) = delete;
        CFOwned& operator= (const CFOwned&) = delete;

        Ref get() const noexcept            { return ref; }

    private:
        Ref ref;
    };

    CFDataRef makeData (const void* data, size_t size)
    {
        return CFDataCreate (kCFAllocatorDefault, static_cast<const UInt8*> (data), static_cast<CFIndex> (size));
    }

    /** "2.1.0" -> { 2, 1, 0, 0 }. Nothing for anything that isn't 2-4 plain numbers. */
    std::optional<std::vector<int>> versionNumbers (const juce::String& version)
    {
        const auto parts = juce::StringArray::fromTokens (version.trim(), ".", {});

        if (parts.size() < 2 || parts.size() > 4)
            return std::nullopt;

        std::vector<int> numbers;

        for (const auto& part : parts)
        {
            if (part.isEmpty() || part.length() > 6 || ! part.containsOnly ("0123456789"))
                return std::nullopt;

            numbers.push_back (part.getIntValue());
        }

        numbers.resize (4, 0);
        return numbers;
    }

    /** A file or tag name without paths or anything odd in it. */
    bool isPlainName (const juce::String& name)
    {
        return name.isNotEmpty() && name.length() < 100 && ! name.startsWithChar ('.')
            && name.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-");
    }

    /** Removes macOS's "downloaded from the internet" flag from a file or a whole bundle. */
    void removeQuarantine (const juce::File& file)
    {
        removexattr (file.getFullPathName().toRawUTF8(), "com.apple.quarantine", XATTR_NOFOLLOW);

        if (file.isDirectory())
            for (const auto& entry : juce::RangedDirectoryIterator (file, true, "*", juce::File::findFilesAndDirectories,
                                                                    juce::File::FollowSymlinks::no))
                removexattr (entry.getFile().getFullPathName().toRawUTF8(), "com.apple.quarantine", XATTR_NOFOLLOW);
    }

    /** The zip holds a folder "Slitage x.y.z" with the bundles in it. */
    juce::File findBundle (const juce::File& unpacked, const juce::String& name)
    {
        if (const auto direct = unpacked.getChildFile (name); direct.isDirectory())
            return direct;

        for (const auto& folder : unpacked.findChildFiles (juce::File::findDirectories, false))
            if (const auto inside = folder.getChildFile (name); inside.isDirectory())
                return inside;

        return {};
    }

    /** ditto is what macOS itself uses for zip files: it keeps permissions and bundles intact. */
    bool unzip (const juce::File& zip, const juce::File& destination, juce::String& error)
    {
        juce::StringArray command;
        command.add ("/usr/bin/ditto");
        command.add ("-x");
        command.add ("-k");
        command.add (zip.getFullPathName());
        command.add (destination.getFullPathName());

        juce::ChildProcess ditto;

        if (! ditto.start (command))
        {
            error = "Could not start the unpacker.";
            return false;
        }

        const auto output = ditto.readAllProcessOutput().trim();

        if (! ditto.waitForProcessToFinish (120000) || ditto.getExitCode() != 0)
        {
            error = "Could not unpack the update.";

            if (output.isNotEmpty())
                error << " " << output;

            return false;
        }

        return true;
    }
} // namespace

//==============================================================================
InstallTargets InstallTargets::forCurrentUser()
{
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    return { home.getChildFile ("Library/Audio/Plug-Ins/Components"),
             home.getChildFile ("Library/Audio/Plug-Ins/VST3"),
             home.getChildFile ("Applications") };
}

juce::String requestHeaders (const juce::String& currentVersion)
{
    return "User-Agent: Slitage/" + currentVersion;
}

bool isNewerVersion (const juce::String& candidate, const juce::String& current)
{
    const auto a = versionNumbers (candidate);
    const auto b = versionNumbers (current);
    return a.has_value() && b.has_value() && *a > *b;
}

bool verifySignature (const juce::MemoryBlock& message, const juce::MemoryBlock& signature,
                      const std::vector<std::uint8_t>& publicKey)
{
    if (publicKey.size() != 65 || publicKey.front() != 0x04 || signature.isEmpty() || signature.getSize() > 256)
        return false;

    const CFOwned<CFDataRef> keyData { makeData (publicKey.data(), publicKey.size()) };
    const void* attributeKeys[] = { kSecAttrKeyType, kSecAttrKeyClass };
    const void* attributeValues[] = { kSecAttrKeyTypeECSECPrimeRandom, kSecAttrKeyClassPublic };
    const CFOwned<CFDictionaryRef> attributes { CFDictionaryCreate (kCFAllocatorDefault, attributeKeys, attributeValues, 2,
                                                                    &kCFTypeDictionaryKeyCallBacks,
                                                                    &kCFTypeDictionaryValueCallBacks) };
    const CFOwned<SecKeyRef> key { SecKeyCreateWithData (keyData.get(), attributes.get(), nullptr) };

    if (key.get() == nullptr)
        return false;

    const CFOwned<CFDataRef> messageData { makeData (message.getData(), message.getSize()) };
    const CFOwned<CFDataRef> signatureData { makeData (signature.getData(), signature.getSize()) };

    return SecKeyVerifySignature (key.get(), kSecKeyAlgorithmECDSASignatureMessageX962SHA256,
                                  messageData.get(), signatureData.get(), nullptr) != 0;
}

std::optional<Release> parseManifest (const juce::String& manifestJson, const std::vector<std::uint8_t>& publicKey,
                                      juce::String& error)
{
    const auto outer = juce::JSON::parse (manifestJson);
    juce::MemoryOutputStream payload, signature;

    if (! outer.isObject()
        || ! juce::Base64::convertFromBase64 (payload, outer.getProperty ("payload", {}).toString())
        || ! juce::Base64::convertFromBase64 (signature, outer.getProperty ("signature", {}).toString())
        || payload.getDataSize() == 0 || signature.getDataSize() == 0)
    {
        error = "The update information could not be read.";
        return std::nullopt;
    }

    if (! verifySignature (payload.getMemoryBlock(), signature.getMemoryBlock(), publicKey))
    {
        error = "The update information is not signed with Slitage's key, so it was ignored.";
        return std::nullopt;
    }

    const auto info = juce::JSON::parse (payload.toUTF8());
    const auto text = [&info] (const char* name) { return info.getProperty (name, {}).toString().trim(); };

    Release release;
    release.version = text ("version");
    release.tag = text ("tag");
    release.file = text ("file");
    release.sha256 = text ("sha256").toLowerCase();
    release.size = static_cast<juce::int64> (info.getProperty ("size", 0));
    release.notes = text ("notes");

    if (text ("product") != "Slitage" || ! versionNumbers (release.version).has_value()
        || ! isPlainName (release.tag) || ! isPlainName (release.file) || ! release.file.endsWithIgnoreCase (".zip")
        || release.sha256.length() != 64 || ! release.sha256.containsOnly ("0123456789abcdef")
        || release.size <= 0 || release.size > maxReleaseBytes)
    {
        error = "The update information is incomplete.";
        return std::nullopt;
    }

    return release;
}

juce::String sha256OfFile (const juce::File& file)
{
    juce::FileInputStream in (file);

    if (! in.openedOk())
        return {};

    CC_SHA256_CTX context;
    CC_SHA256_Init (&context);
    constexpr int chunk = 1 << 16;
    juce::HeapBlock<char> buffer (chunk);

    for (;;)
    {
        const int bytes = in.read (buffer.get(), chunk);

        if (bytes <= 0)
            break;

        CC_SHA256_Update (&context, buffer.get(), static_cast<CC_LONG> (bytes));
    }

    unsigned char digest[CC_SHA256_DIGEST_LENGTH] = {};
    CC_SHA256_Final (digest, &context);
    return juce::String::toHexString (digest, CC_SHA256_DIGEST_LENGTH, 0);
}

juce::String bundleVersion (const juce::File& bundle)
{
    juce::MemoryBlock plist;

    if (! bundle.getChildFile ("Contents/Info.plist").loadFileAsData (plist) || plist.isEmpty())
        return {};

    const CFOwned<CFDataRef> data { makeData (plist.getData(), plist.getSize()) };
    const CFOwned<CFPropertyListRef> list { CFPropertyListCreateWithData (kCFAllocatorDefault, data.get(),
                                                                          kCFPropertyListImmutable, nullptr, nullptr) };

    if (list.get() == nullptr || CFGetTypeID (list.get()) != CFDictionaryGetTypeID())
        return {};

    const void* value = CFDictionaryGetValue (static_cast<CFDictionaryRef> (list.get()), CFSTR ("CFBundleShortVersionString"));

    if (value == nullptr || CFGetTypeID (value) != CFStringGetTypeID())
        return {};

    char text[64] = {};

    if (! CFStringGetCString (static_cast<CFStringRef> (value), text, sizeof (text), kCFStringEncodingUTF8))
        return {};

    return juce::String::fromUTF8 (text);
}

bool installFromZip (const juce::File& zip, const Release& release, const InstallTargets& targets, juce::String& error)
{
    // Unpack next to the plug-in folders, on the same disk, so every bundle can be swapped in with a rename
    const auto pluginRoot = targets.auFolder.getParentDirectory();
    const auto staging = pluginRoot.getChildFile (".slitage-update-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));

    if (! pluginRoot.createDirectory().wasOk() || ! staging.createDirectory().wasOk())
    {
        error = "Slitage is not allowed to write to " + pluginRoot.getFullPathName() + ".";
        return false;
    }

    struct Staging
    {
        juce::File folder;
        bool keep = false;   // if an old version could not be put back, it stays here rather than being lost

        ~Staging()
        {
            if (! keep)
                folder.deleteRecursively();
        }
    } stagingFolder { staging };

    removeQuarantine (zip);
    const auto unpacked = staging.getChildFile ("new");

    if (! unpacked.createDirectory().wasOk() || ! unzip (zip, unpacked, error))
    {
        if (error.isEmpty())
            error = "Could not unpack the update.";

        return false;
    }

    removeQuarantine (unpacked);

    const auto component = findBundle (unpacked, "Slitage.component");
    const auto vst3 = findBundle (unpacked, "Slitage.vst3");

    if (! component.isDirectory() || ! vst3.isDirectory())
    {
        error = "The update does not contain the Slitage plug-ins.";
        return false;
    }

    for (const auto& bundle : { component, vst3 })
    {
        if (const auto version = bundleVersion (bundle); version != release.version)
        {
            error = "The update contains version " + (version.isNotEmpty() ? version : juce::String ("?"))
                  + " instead of " + release.version + ".";
            return false;
        }
    }

    struct Swap
    {
        juce::File installed, previous;
        bool hadPrevious = false;
    };

    std::vector<Swap> swapped;

    const auto swapIn = [&] (const juce::File& bundle, const juce::File& folder)
    {
        const auto installed = folder.getChildFile (bundle.getFileName());
        const auto previous = staging.getChildFile ("previous").getChildFile (folder.getFileName()).getChildFile (bundle.getFileName());
        const bool hadPrevious = installed.exists();

        if (! folder.createDirectory().wasOk() || ! previous.getParentDirectory().createDirectory().wasOk())
            return false;

        if (hadPrevious && ! installed.moveFileTo (previous))
            return false;

        if (! bundle.moveFileTo (installed))
        {
            if (hadPrevious && ! previous.moveFileTo (installed))
                stagingFolder.keep = true;

            return false;
        }

        swapped.push_back ({ installed, previous, hadPrevious });
        return true;
    };

    if (! swapIn (component, targets.auFolder) || ! swapIn (vst3, targets.vst3Folder))
    {
        // Put back what was there before
        for (auto it = swapped.rbegin(); it != swapped.rend(); ++it)
        {
            it->installed.deleteRecursively();

            if (it->hadPrevious && ! it->previous.moveFileTo (it->installed))
                stagingFolder.keep = true;
        }

        error = "Could not replace the installed plug-ins in " + pluginRoot.getFullPathName() + ".";
        return false;
    }

    // The standalone app is only updated where it is already installed. If macOS stops Slitage from
    // changing it, the plug-ins are updated anyway.
    const auto app = findBundle (unpacked, "Slitage.app");

    if (app.isDirectory() && targets.appFolder.getChildFile ("Slitage.app").isDirectory() && bundleVersion (app) == release.version)
        swapIn (app, targets.appFolder);

    return true;
}
} // namespace slitage::update
