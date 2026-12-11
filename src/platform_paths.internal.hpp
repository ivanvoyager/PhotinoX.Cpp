#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace photinox::detail
{
    [[nodiscard]] std::string GetDefaultUserDataFolder();
    [[nodiscard]] std::filesystem::path GetExecutablePath();
    [[nodiscard]] std::filesystem::path GetExecutableDirectory();
    // File name of the running executable without its extension, the same default the managed
    // binding uses for the application name. Falls back to "PhotinoX" when the path is unreadable.
    [[nodiscard]] std::string GetExecutableName();
    [[nodiscard]] std::filesystem::path PathFromUtf8(std::string_view value);
    [[nodiscard]] std::string PathToFileUrl(const std::filesystem::path& path);
}