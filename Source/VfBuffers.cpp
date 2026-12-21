#include <algorithm>
#include <cstring>

#include "VfBuffers.h"

//-----------------------------------------------------------------------------

namespace
{
	constexpr auto	minCoreUv = 300'000;
	constexpr auto	maxCoreUv = 1'300'000;
	constexpr auto	minBoostKhz = 1'200'000;
	constexpr auto	minPlausiblePoints = size_t ( 16 );
}
//-----------------------------------------------------------------------------

namespace vfBuffers
{
	int32_t read32 ( const uint8_t* bytes )
	{
		auto	value = int32_t ( 0 );
		std::memcpy ( &value, bytes, sizeof ( value ) );
		return value;
	}

	void write32 ( uint8_t* bytes, int32_t value )
	{
		std::memcpy ( bytes, &value, sizeof ( value ) );
	}

	std::vector<StatusPoint> decodeStatus ( const std::vector<uint8_t>& status )
	{
		auto	points = std::vector<StatusPoint> {};

		for ( auto i = size_t ( 0 ); i < maxPoints; ++i )
		{
			const auto	at = statusBase + i * statusStride;
			if ( at + statusStride > status.size () )
				break;

			const auto	type = read32 ( status.data () + at + statusType );
			const auto	khz = read32 ( status.data () + at + statusFrequency );
			const auto	uv = read32 ( status.data () + at + statusVoltage );

			if ( type != 0 || uv < minCoreUv || uv > maxCoreUv )
				break;
			if ( ! points.empty () && uv <= points.back ().uv )
				break;

			points.push_back ( { uv, std::max ( khz, 0 ) } );
		}

		return points;
	}

	bool isPlausible ( const std::vector<StatusPoint>& points )
	{
		if ( points.size () < minPlausiblePoints )
			return false;

		const auto	top = std::ranges::max ( points, {}, &StatusPoint::khz );
		return top.khz >= minBoostKhz;
	}

	int readDelta ( const std::vector<uint8_t>& control, size_t point )
	{
		return read32 ( control.data () + controlDeltaBase + point * controlStride );
	}

	void writeDelta ( std::vector<uint8_t>& control, size_t point, int khz )
	{
		write32 ( control.data () + controlDeltaBase + point * controlStride, khz );
	}
}
//-----------------------------------------------------------------------------
