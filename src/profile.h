// The last applied curve, stored as the absolute clock per anchor.
#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace vf
{

struct Profile
{
    int capUv = 0;
    int targetKhz = 0;
    std::vector<int> uv;
    std::vector<int> clockKhz;
};

// Version 1 stored offsets; it is not read, so an old file is never taken for clocks.
inline constexpr int profileVersion = 2;

inline bool saveProfile (const std::filesystem::path& file, const Profile& profile)
{
    std::error_code ec;
    std::filesystem::create_directories (file.parent_path(), ec);

    std::ofstream out (file, std::ios::trunc);

    out << "ultraUnderVolt " << profileVersion << '\n'
        << profile.capUv << ' ' << profile.targetKhz << '\n'
        << profile.uv.size() << '\n';

    for (size_t i = 0; i < profile.uv.size(); ++i)
        out << profile.uv[i] << ' ' << profile.clockKhz[i] << '\n';

    return out.good();
}

inline bool loadProfile (const std::filesystem::path& file, Profile& profile)
{
    std::ifstream in (file);
    std::string magic;
    int version = 0;
    size_t count = 0;

    if (! (in >> magic >> version >> profile.capUv >> profile.targetKhz >> count)
        || magic != "ultraUnderVolt" || version != profileVersion || count > 1024)
        return false;

    profile.uv.assign (count, 0);
    profile.clockKhz.assign (count, 0);

    for (size_t i = 0; i < count; ++i)
        if (! (in >> profile.uv[i] >> profile.clockKhz[i]))
            return false;

    return true;
}

} // namespace vf
