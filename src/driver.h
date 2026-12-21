#pragma once

#include <memory>
#include <string>
#include <vector>

namespace vf
{

struct Reading
{
    int uv = 0;
    int effectiveKhz = 0; // stock clock + active offset
    int deltaKhz = 0;     // active offset
};

class Driver
{
public:
    virtual ~Driver() = default;

    virtual std::wstring name() const = 0;

    // Core-clock points, lowest voltage first.
    virtual bool read (std::vector<Reading>& points, std::wstring& error) = 0;

    // One offset per point returned by read(). Needs an elevated process. The write is read back;
    // on a mismatch the previous offsets are restored and false is returned.
    virtual bool write (const std::vector<int>& deltasKhz, std::wstring& error) = 0;
};

std::unique_ptr<Driver> makeNvapiDriver (std::wstring& error);
std::unique_ptr<Driver> makeDemoDriver(); // synthetic curve, touches no hardware

} // namespace vf
