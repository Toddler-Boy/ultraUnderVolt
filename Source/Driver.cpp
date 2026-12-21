#include <cmath>
#include <cstdlib>
#include <cstring>

#include <windows.h>

#include "Driver.h"
#include "VfBuffers.h"

//-----------------------------------------------------------------------------

namespace
{
	using QueryFn = void* ( __cdecl* ) ( uint32_t );
	using InitializeFn = int ( __cdecl* ) ();
	using EnumerateFn = int ( __cdecl* ) ( void**, uint32_t* );
	using NameFn = int ( __cdecl* ) ( void*, char* );
	using ErrorFn = int ( __cdecl* ) ( int, char* );
	using StructFn = int ( __cdecl* ) ( void*, void* );

	// The driver may round an offset by a clock bin
	constexpr auto	verifyToleranceKhz = 16'000;

	constexpr auto	maxGpus = size_t ( 64 );

	std::wstring widen ( const char* text )
	{
		auto	wide = std::wstring {};
		for ( auto* c = text; *c != 0; ++c )
			wide += wchar_t ( static_cast<unsigned char> ( *c ) );

		return wide;
	}

	class Nvapi final : public driver::Driver
	{
	public:
		~Nvapi () override
		{
			if ( unload != nullptr )
				unload ();
			if ( dll != nullptr )
				FreeLibrary ( dll );
		}

		[[ nodiscard ]] bool open ( std::wstring& error )
		{
			dll = LoadLibraryExW ( L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 );
			if ( dll == nullptr )
			{
				error = L"The NVIDIA driver could not be found. Is an NVIDIA graphics driver installed?\n\nnvapi64.dll";
				return false;
			}

			const auto	query = reinterpret_cast<QueryFn> ( reinterpret_cast<void*> ( GetProcAddress ( dll, "nvapi_QueryInterface" ) ) );
			if ( query == nullptr )
			{
				error = L"The NVIDIA driver has no nvapi_QueryInterface export.";
				return false;
			}

			const auto	initialize = reinterpret_cast<InitializeFn> ( query ( vfBuffers::idInitialize ) );
			const auto	enumerate = reinterpret_cast<EnumerateFn> ( query ( vfBuffers::idEnumPhysicalGpus ) );
			const auto	fullName = reinterpret_cast<NameFn> ( query ( vfBuffers::idGetFullName ) );

			errorMessage = reinterpret_cast<ErrorFn> ( query ( vfBuffers::idGetErrorMessage ) );
			getInfo = reinterpret_cast<StructFn> ( query ( vfBuffers::idVfPointsInfo ) );
			getStatus = reinterpret_cast<StructFn> ( query ( vfBuffers::idVfPointsStatus ) );
			getControl = reinterpret_cast<StructFn> ( query ( vfBuffers::idVfPointsGetControl ) );
			setControl = reinterpret_cast<StructFn> ( query ( vfBuffers::idVfPointsSetControl ) );

			if ( initialize == nullptr || enumerate == nullptr || getInfo == nullptr || getStatus == nullptr || getControl == nullptr
				 || setControl == nullptr )
			{
				error = L"This NVIDIA driver does not offer the voltage/frequency curve.";
				return false;
			}

			if ( const auto status = initialize (); status != 0 )
			{
				error = L"The NVIDIA driver could not be started.\n\n" + describe ( status );
				return false;
			}

			unload = reinterpret_cast<InitializeFn> ( query ( vfBuffers::idUnload ) );

			void*	handles[ maxGpus ] = {};
			auto	count = uint32_t ( 0 );

			if ( const auto status = enumerate ( handles, &count ); status != 0 || count == 0 )
			{
				error = L"No NVIDIA graphics card was found.\n\n" + describe ( status );
				return false;
			}

			gpu = handles[ 0 ];

			char	text[ 64 ] = {};
			if ( fullName != nullptr && fullName ( gpu, text ) == 0 )
				gpuName = widen ( text );

			return true;
		}

		std::wstring name () const override { return gpuName; }

		bool read ( std::vector<driver::Reading>& points, std::wstring& error ) override
		{
			auto	mask = std::vector<uint8_t> {};
			auto	status = std::vector<uint8_t> {};
			auto	control = std::vector<uint8_t> {};

			if ( ! readMask ( mask, error )
				 || ! get ( getStatus, vfBuffers::statusSize, mask, status, L"reading the curve", error )
				 || ! get ( getControl, vfBuffers::controlSize, mask, control, L"reading the curve offsets", error ) )
				return false;

			const auto	decoded = vfBuffers::decodeStatus ( status );
			if ( ! vfBuffers::isPlausible ( decoded ) )
			{
				error = L"The curve read back empty or collapsed. This driver may use a different layout.";
				return false;
			}

			points.clear ();
			for ( auto i = size_t ( 0 ); i < decoded.size (); ++i )
				points.push_back ( { decoded[ i ].uv, decoded[ i ].khz, vfBuffers::readDelta ( control, i ) } );

			return true;
		}

		bool write ( const std::vector<int>& deltasKhz, std::wstring& error ) override
		{
			auto	mask = std::vector<uint8_t> {};
			auto	status = std::vector<uint8_t> {};
			auto	control = std::vector<uint8_t> {};

			if ( ! readMask ( mask, error )
				 || ! get ( getStatus, vfBuffers::statusSize, mask, status, L"reading the curve", error )
				 || ! get ( getControl, vfBuffers::controlSize, mask, control, L"reading the curve offsets", error ) )
				return false;

			// Only the core clock points are ours to touch; the table also holds the memory clock
			if ( vfBuffers::decodeStatus ( status ).size () != deltasKhz.size () )
			{
				error = L"The curve changed since it was read. Nothing was written.";
				return false;
			}

			const auto	previous = control;

			for ( auto i = size_t ( 0 ); i < deltasKhz.size (); ++i )
				vfBuffers::writeDelta ( control, i, deltasKhz[ i ] );

			if ( ! set ( control, mask, error ) )
				return false;

			auto	check = std::vector<uint8_t> {};
			if ( ! get ( getControl, vfBuffers::controlSize, mask, check, L"checking the write", error ) )
				return false;

			for ( auto i = size_t ( 0 ); i < deltasKhz.size (); ++i )
			{
				const auto	kept = vfBuffers::readDelta ( check, i );
				if ( std::abs ( kept - deltasKhz[ i ] ) <= verifyToleranceKhz )
					continue;

				auto	restore = previous;
				auto	ignored = std::wstring {};
				set ( restore, mask, ignored );

				error = L"The driver did not keep the new curve, so the previous one was put back.\n\nPoint " + std::to_wstring ( i ) + L": wrote "
					  + std::to_wstring ( deltasKhz[ i ] / 1000 ) + L" MHz, read " + std::to_wstring ( kept / 1000 ) + L" MHz";
				return false;
			}

			return true;
		}

	private:
		std::wstring describe ( int status ) const
		{
			char	text[ 64 ] = {};
			if ( errorMessage != nullptr && errorMessage ( status, text ) == 0 )
				return widen ( text ) + L" (" + std::to_wstring ( status ) + L")";

			return L"NVAPI status " + std::to_wstring ( status );
		}

		bool readMask ( std::vector<uint8_t>& mask, std::wstring& error )
		{
			auto	info = std::vector<uint8_t> {};
			if ( ! get ( getInfo, vfBuffers::infoSize, {}, info, L"reading the point mask", error ) )
				return false;

			mask.assign ( info.begin () + vfBuffers::maskOffset, info.begin () + vfBuffers::maskOffset + vfBuffers::maskBytes );
			return true;
		}

		// The mask names the point slots to fill; the driver fails the whole call for a slot the card does not have, so it
		// always comes from the card (readMask)
		bool get ( StructFn fn, size_t size, const std::vector<uint8_t>& mask, std::vector<uint8_t>& out, const wchar_t* what, std::wstring& error )
		{
			out.assign ( size, 0 );
			vfBuffers::write32 ( out.data (), int32_t ( vfBuffers::versionWord ( size, 1 ) ) );

			if ( ! mask.empty () )
				std::memcpy ( out.data () + vfBuffers::maskOffset, mask.data (), vfBuffers::maskBytes );

			if ( const auto status = fn ( gpu, out.data () ); status != 0 )
			{
				error = std::wstring ( L"The NVIDIA driver failed " ) + what + L".\n\n" + describe ( status );
				return false;
			}

			return true;
		}

		bool set ( std::vector<uint8_t>& control, const std::vector<uint8_t>& mask, std::wstring& error )
		{
			vfBuffers::write32 ( control.data (), int32_t ( vfBuffers::versionWord ( vfBuffers::controlSize, 1 ) ) );
			std::memcpy ( control.data () + vfBuffers::maskOffset, mask.data (), vfBuffers::maskBytes );

			if ( const auto status = setControl ( gpu, control.data () ); status != 0 )
			{
				error = L"The NVIDIA driver failed writing the curve.\n\n" + describe ( status );
				return false;
			}

			return true;
		}

		HMODULE			dll = nullptr;
		void*			gpu = nullptr;
		std::wstring	gpuName = L"NVIDIA GPU";
		InitializeFn	unload = nullptr;
		ErrorFn			errorMessage = nullptr;
		StructFn		getInfo = nullptr;
		StructFn		getStatus = nullptr;
		StructFn		getControl = nullptr;
		StructFn		setControl = nullptr;
	};

	class Demo final : public driver::Driver
	{
	public:
		// Shaped like a 50 series table: 5-5-5-10 mV steps, the clock flattening toward the top
		Demo ()
		{
			auto	uv = 450'000;
			for ( auto i = 0; uv <= 1'075'000; ++i )
			{
				const auto	t = ( uv - 450'000 ) / 625'000.0;
				const auto	khz = int ( 225'000.0 + 2'900'000.0 * std::pow ( t, 0.62 ) );

				points.push_back ( { uv, khz - khz % 7'500, 0 } );
				uv += ( i % 4 == 3 ) ? 10'000 : 5'000;
			}
		}

		std::wstring name () const override { return L"Demo GPU (no hardware access)"; }

		bool read ( std::vector<driver::Reading>& out, std::wstring& ) override
		{
			out = points;
			return true;
		}

		bool write ( const std::vector<int>& deltasKhz, std::wstring& error ) override
		{
			if ( deltasKhz.size () != points.size () )
			{
				error = L"The curve changed since it was read. Nothing was written.";
				return false;
			}

			for ( auto i = size_t ( 0 ); i < points.size (); ++i )
			{
				points[ i ].effectiveKhz += deltasKhz[ i ] - points[ i ].deltaKhz;
				points[ i ].deltaKhz = deltasKhz[ i ];
			}

			return true;
		}

	private:
		std::vector<driver::Reading>	points;
	};
}
//-----------------------------------------------------------------------------

namespace driver
{
	std::unique_ptr<Driver> open ( bool demo, std::wstring& error )
	{
		if ( demo )
			return std::make_unique<Demo> ();

		auto	nvapi = std::make_unique<Nvapi> ();
		if ( ! nvapi->open ( error ) )
			return nullptr;

		return nvapi;
	}
}
//-----------------------------------------------------------------------------
