#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

//-----------------------------------------------------------------------------

// Byte layout of the undocumented NVAPI V/F point structures: version 1 of each, as open-source tools confirmed it against
// Afterburner on RTX 50 cards. NVIDIA can change it in any driver release

namespace vfBuffers
{
	// nvapi_QueryInterface ids
	constexpr auto	idInitialize = uint32_t ( 0x0150E828 );
	constexpr auto	idUnload = uint32_t ( 0xD22BDD7E );
	constexpr auto	idGetErrorMessage = uint32_t ( 0x6C2D048C );
	constexpr auto	idEnumPhysicalGpus = uint32_t ( 0xE5AC921F );
	constexpr auto	idGetFullName = uint32_t ( 0xCEEE8E9F );
	constexpr auto	idVfPointsInfo = uint32_t ( 0x507B4B59 );		// which point slots the card has
	constexpr auto	idVfPointsStatus = uint32_t ( 0x21537AD4 );		// the live clocks
	constexpr auto	idVfPointsGetControl = uint32_t ( 0x23F1B133 );	// the offsets
	constexpr auto	idVfPointsSetControl = uint32_t ( 0x0733E009 );

	constexpr auto	infoSize = size_t ( 6188 );
	constexpr auto	statusSize = size_t ( 7208 );
	constexpr auto	controlSize = size_t ( 9248 );

	// Every struct starts with a version word, the V/F point structs follow it with a slot mask
	constexpr auto	maskOffset = size_t ( 4 );
	constexpr auto	maskBytes = size_t ( 32 );

	// Status: one 28 byte record per point slot
	constexpr auto	statusBase = size_t ( 0x40 );
	constexpr auto	statusStride = size_t ( 28 );
	constexpr auto	statusType = size_t ( 0x04 );	// 0 = core clock, 1 = memory clock
	constexpr auto	statusFrequency = size_t ( 0x08 );	// kHz
	constexpr auto	statusVoltage = size_t ( 0x0C );	// microvolts

	// Control: one 36 byte record per point slot, the signed kHz offset inside it
	constexpr auto	controlDeltaBase = size_t ( 0x58 );
	constexpr auto	controlStride = size_t ( 36 );

	constexpr auto	maxPoints = size_t ( 255 );

	static_assert ( statusBase + maxPoints * statusStride <= statusSize );
	static_assert ( controlDeltaBase + ( maxPoints - 1 ) * controlStride + 4 <= controlSize );

	struct StatusPoint
	{
		int	uv;
		int	khz;
	};

	[[ nodiscard ]] constexpr uint32_t versionWord ( size_t size, uint32_t version ) { return uint32_t ( size ) | ( version << 16 ); }

	[[ nodiscard ]] int32_t read32 ( const uint8_t* bytes );
	void write32 ( uint8_t* bytes, int32_t value );

	// The core clock points of a status buffer, lowest voltage first; the walk ends at the first memory clock slot,
	// implausible voltage or break in the ascent
	[[ nodiscard ]] std::vector<StatusPoint> decodeStatus ( const std::vector<uint8_t>& status );

	// A real curve has enough points and climbs to a boost clock; the clocks can read back collapsed for a moment around
	// a power state change
	[[ nodiscard ]] bool isPlausible ( const std::vector<StatusPoint>& points );

	[[ nodiscard ]] int readDelta ( const std::vector<uint8_t>& control, size_t point );
	void writeDelta ( std::vector<uint8_t>& control, size_t point, int khz );
}
//-----------------------------------------------------------------------------
