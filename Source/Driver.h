#pragma once

#include <memory>
#include <string>
#include <vector>

//-----------------------------------------------------------------------------

// The GPU's voltage/frequency points as the driver has them: live clocks and per-point offsets

namespace driver
{
	struct Reading
	{
		int	uv;
		int	effectiveKhz;	// the live clock; the driver holds some points at a floor whatever their offset
		int	deltaKhz;		// the offset
	};

	class Driver
	{
	public:
		virtual ~Driver () = default;

		[[ nodiscard ]] virtual std::wstring name () const = 0;

		// The core clock points, lowest voltage first
		[[ nodiscard ]] virtual bool read ( std::vector<Reading>& points, std::wstring& error ) = 0;

		// One offset per point read () returns; needs an elevated process. Read back after writing, on a mismatch the
		// previous offsets are restored
		[[ nodiscard ]] virtual bool write ( const std::vector<int>& deltasKhz, std::wstring& error ) = 0;
	};

	// The first NVIDIA GPU, or with demo a synthetic curve that touches no hardware
	[[ nodiscard ]] std::unique_ptr<Driver> open ( bool demo, std::wstring& error );
}
//-----------------------------------------------------------------------------
