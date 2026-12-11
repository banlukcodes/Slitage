#pragma once

// Where Slitage looks for new versions: the GitHub releases of the project. The plug-in reads
// <releaseFeed>/latest/download/slitage-update.json and downloads <releaseFeed>/download/<tag>/<zip>,
// which is the layout scripts/publish-release.sh uploads.
//
// Empty switches the update button off, for example in a copy of the project that has no releases.

namespace slitage::update
{
inline constexpr const char* releaseFeed = "https://github.com/banlukcodes/Slitage/releases";
} // namespace slitage::update
