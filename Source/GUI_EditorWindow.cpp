#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <windows.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <windowsx.h>
#include <wrl/client.h>

#include "GUI_EditorWindow.h"
#include "Updater.h"

//-----------------------------------------------------------------------------

namespace
{
	namespace color
	{
		constexpr auto	window = uint32_t ( 0x14161A );
		constexpr auto	plot = uint32_t ( 0x1B1E24 );
		constexpr auto	grid = uint32_t ( 0x2A2E37 );
		constexpr auto	outline = uint32_t ( 0x3A404B );
		constexpr auto	text = uint32_t ( 0xD5D9E0 );
		constexpr auto	dim = uint32_t ( 0x808896 );
		constexpr auto	stock = uint32_t ( 0x8D95A3 );
		constexpr auto	accent = uint32_t ( 0x4CC2FF );
		constexpr auto	live = uint32_t ( 0xB79CFF );
		constexpr auto	good = uint32_t ( 0x5FD38D );
		constexpr auto	warning = uint32_t ( 0xF2B94B );
		constexpr auto	bad = uint32_t ( 0xFF6B6B );
		constexpr auto	control = uint32_t ( 0x242830 );
		constexpr auto	black = uint32_t ( 0x000000 );
	}

	constexpr auto	updateMessage = UINT ( WM_APP + 1 );
	constexpr auto	title = L"ultraUnderVolt " APP_VERSION;
	constexpr auto	titleUpdated = L"ultraUnderVolt " APP_VERSION L" (update installed, starts next time)";

	constexpr auto	barHeight = 64.0f;
	constexpr auto	handleRadius = 7.0f;
	constexpr auto	handleGrab = 16.0f;
	constexpr auto	dragStepKhz = 5'000;
	constexpr auto	fineStepKhz = 1'000;
	constexpr auto	maxFieldDigits = size_t ( 4 );
	constexpr auto	defaultDpi = 96.0f;

	struct Rect
	{
		float	left = 0.0f;
		float	top = 0.0f;
		float	right = 0.0f;
		float	bottom = 0.0f;

		[[ nodiscard ]] float width () const { return right - left; }
		[[ nodiscard ]] float height () const { return bottom - top; }
		[[ nodiscard ]] bool contains ( float x, float y ) const { return x >= left && x < right && y >= top && y < bottom; }
		[[ nodiscard ]] D2D1_RECT_F d2d () const { return D2D1::RectF ( left, top, right, bottom ); }
	};

	enum class Focus
	{
		none,
		voltage,
		clock
	};

	enum class Hot
	{
		none,
		handle,
		voltage,
		clock,
		checkbox,
		quiet,
		reset,
		apply
	};

	std::wstring mhz ( int khz )
	{
		return std::to_wstring ( ( khz + ( khz >= 0 ? 500 : -500 ) ) / 1000 );
	}

	std::wstring mv ( int uv )
	{
		return std::to_wstring ( ( uv + 500 ) / 1000 );
	}

	std::wstring signedMhz ( int khz )
	{
		return ( khz >= 0 ? L"+" : L"" ) + mhz ( khz ) + L" MHz";
	}

	class Window
	{
	public:
		explicit Window ( Tuning& tuningToShow ) : tuning ( tuningToShow ) {}

		[[ nodiscard ]] bool create ()
		{
			if ( FAILED ( D2D1CreateFactory ( D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf () ) )
				 || FAILED ( DWriteCreateFactory ( DWRITE_FACTORY_TYPE_SHARED, __uuidof ( IDWriteFactory ), reinterpret_cast<IUnknown**> ( dwrite.GetAddressOf () ) ) ) )
				return false;

			if ( ! makeFormat ( fontTitle, 16.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD ) || ! makeFormat ( fontBody, 13.0f, DWRITE_FONT_WEIGHT_NORMAL )
				 || ! makeFormat ( fontSmall, 11.0f, DWRITE_FONT_WEIGHT_NORMAL ) )
				return false;

			const float	dashes[] = { 4.0f, 3.0f };
			const auto	roundStyle = D2D1::StrokeStyleProperties ( D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND );
			const auto	dashedStyle = D2D1::StrokeStyleProperties ( D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND, 10.0f,
																	D2D1_DASH_STYLE_CUSTOM );

			if ( FAILED ( d2d->CreateStrokeStyle ( roundStyle, nullptr, 0, strokeRound.GetAddressOf () ) )
				 || FAILED ( d2d->CreateStrokeStyle ( dashedStyle, dashes, 2, strokeDashed.GetAddressOf () ) ) )
				return false;

			const auto	instance = GetModuleHandleW ( nullptr );

			auto	windowClass = WNDCLASSEXW {};
			windowClass.cbSize = sizeof ( windowClass );
			windowClass.lpfnWndProc = windowProc;
			windowClass.hInstance = instance;
			windowClass.hCursor = LoadCursorW ( nullptr, IDC_ARROW );
			windowClass.hIcon = LoadIconW ( nullptr, IDI_APPLICATION );
			windowClass.lpszClassName = L"ultraUnderVolt";
			RegisterClassExW ( &windowClass );

			const auto	systemDpi = int ( GetDpiForSystem () );

			handle = CreateWindowExW ( 0, windowClass.lpszClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
									   MulDiv ( 1060, systemDpi, 96 ), MulDiv ( 680, systemDpi, 96 ), nullptr, nullptr, instance, this );
			if ( handle == nullptr )
				return false;

			const auto	dark = BOOL ( TRUE );
			DwmSetWindowAttribute ( handle, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof ( dark ) );

			ShowWindow ( handle, SW_SHOWNORMAL );

			// An installed update waits for the next start, so an unapplied handle is never lost to a restart
			updater::start ( { L"Toddler-Boy/ultraUnderVolt", L"ultraUnderVolt.exe", L"ultraUnderVolt", L"" APP_VERSION, handle, updateMessage } );
			return true;
		}

	private:
		//-------------------------------------------------------------------------
		// Numeric fields

		void beginEdit ( Focus field )
		{
			focus = field;
			editText = field == Focus::voltage ? mv ( capUv () ) : mhz ( tuning.targetKhz () );
			isEditFresh = true;
		}

		void commitEdit ( bool keepFocus )
		{
			if ( focus == Focus::none )
				return;

			auto	value = 0;
			const auto	isNumber = ! editText.empty () && ! isEditFresh && parse ( editText, value );

			if ( isNumber && focus == Focus::voltage )
				tuning.setHandle ( curve::nearestAnchor ( tuning.anchors (), value * 1000 ), tuning.targetKhz () );
			else if ( isNumber )
				tuning.setHandle ( tuning.cap (), value * 1000 );

			if ( keepFocus )
				beginEdit ( focus );
			else
				focus = Focus::none;
		}

		static bool parse ( const std::wstring& text, int& value )
		{
			auto	narrow = std::string {};
			for ( const auto c : text )
				narrow += char ( c );

			return std::from_chars ( narrow.data (), narrow.data () + narrow.size (), value ).ec == std::errc {};
		}

		void step ( int direction, bool fine )
		{
			const auto	isVoltage = focus == Focus::voltage;
			commitEdit ( true );

			if ( isVoltage )
				moveCap ( direction );
			else
				tuning.setHandle ( tuning.cap (), tuning.targetKhz () + direction * ( fine ? fineStepKhz : dragStepKhz ) );

			if ( focus != Focus::none )
				beginEdit ( focus );
		}

		void moveCap ( int direction )
		{
			if ( direction > 0 || tuning.cap () > 0 )
				tuning.setHandle ( direction > 0 ? tuning.cap () + 1 : tuning.cap () - 1, tuning.targetKhz () );
		}

		//-------------------------------------------------------------------------
		// Geometry

		[[ nodiscard ]] int capUv () const { return tuning.anchors ()[ tuning.cap () ].uv; }

		[[ nodiscard ]] float xOf ( int khz ) const
		{
			return plot.left + float ( khz ) / float ( maxKhz ) * plot.width ();
		}

		[[ nodiscard ]] float yOf ( int uv ) const
		{
			const auto&	anchors = tuning.anchors ();
			const auto	span = float ( anchors.back ().uv - anchors.front ().uv );
			return plot.bottom - float ( uv - anchors.front ().uv ) / span * plot.height ();
		}

		[[ nodiscard ]] int khzAt ( float x ) const
		{
			const auto	t = std::clamp ( ( x - plot.left ) / plot.width (), 0.0f, 1.0f );
			return int ( t * float ( maxKhz ) );
		}

		[[ nodiscard ]] int uvAt ( float y ) const
		{
			const auto&	anchors = tuning.anchors ();
			const auto	t = std::clamp ( ( plot.bottom - y ) / plot.height (), 0.0f, 1.0f );
			return anchors.front ().uv + int ( t * float ( anchors.back ().uv - anchors.front ().uv ) );
		}

		// An eighth above the stock top, rounded up to 250 MHz
		void updateRange ()
		{
			const auto	top = std::ranges::max ( tuning.anchors (), {}, &curve::Anchor::stockKhz ).stockKhz;
			maxKhz = ( ( top + top / 8 ) / 250'000 + 1 ) * 250'000;
		}

		[[ nodiscard ]] float textWidth ( IDWriteTextFormat* format, const std::wstring& text ) const
		{
			auto	textLayout = Microsoft::WRL::ComPtr<IDWriteTextLayout> {};
			auto	metrics = DWRITE_TEXT_METRICS {};

			if ( SUCCEEDED ( dwrite->CreateTextLayout ( text.c_str (), UINT32 ( text.size () ), format, 4096.0f, 64.0f, textLayout.GetAddressOf () ) ) )
				textLayout->GetMetrics ( &metrics );

			return metrics.widthIncludingTrailingWhitespace;
		}

		void layout ()
		{
			updateRange ();
			plot = { 72.0f, 104.0f, width - 28.0f, height - barHeight - 40.0f };

			const auto	centerY = height - barHeight * 0.5f;
			const auto	top = centerY - 16.0f;
			const auto	bottom = centerY + 16.0f;
			const auto	fieldWidth = 76.0f;
			auto		x = 24.0f;

			const auto	place = [ & ] ( Rect& area, float w, float gapAfter )
			{
				area = { x, top, x + w, bottom };
				x += w + gapAfter;
			};

			place ( labelVoltage, textWidth ( fontBody.Get (), L"Voltage cap" ), 10.0f );
			place ( fieldVoltage, fieldWidth, 8.0f );
			place ( unitVoltage, textWidth ( fontBody.Get (), L"mV" ), 28.0f );
			place ( labelClock, textWidth ( fontBody.Get (), L"Clock" ), 10.0f );
			place ( fieldClock, fieldWidth, 8.0f );
			place ( unitClock, textWidth ( fontBody.Get (), L"MHz" ), 32.0f );

			checkbox = { x, centerY - 9.0f, x + 18.0f, centerY + 9.0f };
			labelCheckbox = { x + 26.0f, top, x + 26.0f + textWidth ( fontBody.Get (), L"Apply at logon" ), bottom };
			checkboxHit = { checkbox.left - 4.0f, top, labelCheckbox.right + 4.0f, bottom };

			buttonApply = { width - 24.0f - 104.0f, top, width - 24.0f, bottom };
			buttonReset = { buttonApply.left - 12.0f - 132.0f, top, buttonApply.left - 12.0f, bottom };
			buttonQuiet = tuning.hasQuietPreset () ? Rect { buttonReset.left - 12.0f - 80.0f, top, buttonReset.left - 12.0f, bottom } : Rect {};
		}

		[[ nodiscard ]] Hot hitTest ( float x, float y ) const
		{
			const auto	dx = x - xOf ( tuning.targetKhz () );
			const auto	dy = y - yOf ( capUv () );

			if ( dx * dx + dy * dy <= handleGrab * handleGrab )
				return Hot::handle;
			if ( fieldVoltage.contains ( x, y ) )
				return Hot::voltage;
			if ( fieldClock.contains ( x, y ) )
				return Hot::clock;
			if ( checkboxHit.contains ( x, y ) )
				return Hot::checkbox;
			if ( buttonQuiet.contains ( x, y ) )
				return Hot::quiet;
			if ( buttonReset.contains ( x, y ) )
				return Hot::reset;
			if ( buttonApply.contains ( x, y ) )
				return Hot::apply;

			return Hot::none;
		}

		//-------------------------------------------------------------------------
		// Drawing

		[[ nodiscard ]] bool makeFormat ( Microsoft::WRL::ComPtr<IDWriteTextFormat>& format, float size, DWRITE_FONT_WEIGHT weight )
		{
			if ( FAILED ( dwrite->CreateTextFormat ( L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us",
													  format.GetAddressOf () ) ) )
				return false;

			format->SetParagraphAlignment ( DWRITE_PARAGRAPH_ALIGNMENT_CENTER );
			format->SetWordWrapping ( DWRITE_WORD_WRAPPING_NO_WRAP );
			return true;
		}

		ID2D1SolidColorBrush* fill ( uint32_t rgb, float alpha = 1.0f )
		{
			brush->SetColor ( D2D1::ColorF ( rgb, alpha ) );
			return brush.Get ();
		}

		void text ( const std::wstring& string, const Rect& area, IDWriteTextFormat* format, uint32_t rgb,
					DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING )
		{
			format->SetTextAlignment ( alignment );
			target->DrawText ( string.c_str (), UINT32 ( string.size () ), format, area.d2d (), fill ( rgb ), D2D1_DRAW_TEXT_OPTIONS_CLIP );
		}

		[[ nodiscard ]] Microsoft::WRL::ComPtr<ID2D1PathGeometry> path ( const std::vector<D2D1_POINT_2F>& points, bool isClosed )
		{
			auto	geometry = Microsoft::WRL::ComPtr<ID2D1PathGeometry> {};
			auto	sink = Microsoft::WRL::ComPtr<ID2D1GeometrySink> {};

			if ( points.size () < 2 || FAILED ( d2d->CreatePathGeometry ( geometry.GetAddressOf () ) ) || FAILED ( geometry->Open ( sink.GetAddressOf () ) ) )
				return nullptr;

			sink->BeginFigure ( points.front (), isClosed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW );
			sink->AddLines ( points.data () + 1, UINT32 ( points.size () - 1 ) );
			sink->EndFigure ( isClosed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN );
			sink->Close ();
			return geometry;
		}

		void polyline ( const std::vector<D2D1_POINT_2F>& points, uint32_t rgb, float thickness, ID2D1StrokeStyle* style )
		{
			if ( const auto geometry = path ( points, false ) )
				target->DrawGeometry ( geometry.Get (), fill ( rgb ), thickness, style );
		}

		// The lowest voltage at which each clock is reached; flat runs, where more voltage brings no more clock, are left out
		template <typename ClockAt>
		[[ nodiscard ]] std::vector<D2D1_POINT_2F> curvePoints ( ClockAt clockAt ) const
		{
			const auto&	anchors = tuning.anchors ();
			auto		points = std::vector<D2D1_POINT_2F> {};
			auto		top = -1;

			for ( auto i = size_t ( 0 ); i < anchors.size (); ++i )
			{
				if ( const auto khz = clockAt ( i ); khz > top )
				{
					points.push_back ( D2D1::Point2F ( xOf ( khz ), yOf ( anchors[ i ].uv ) ) );
					top = khz;
				}
			}

			return points;
		}

		// Where the handle can go: for every usable cap, the clocks between its lowest and highest allowed plateau
		void drawAllowedArea ()
		{
			const auto&	anchors = tuning.anchors ();
			const auto	first = tuning.firstUsableCap ();
			auto		outline = std::vector<D2D1_POINT_2F> {};

			for ( auto i = first; i < anchors.size (); ++i )
				outline.push_back ( D2D1::Point2F ( xOf ( tuning.allowedClocks ( i ).hiKhz ), yOf ( anchors[ i ].uv ) ) );

			for ( auto i = anchors.size (); i-- > first; )
				outline.push_back ( D2D1::Point2F ( xOf ( tuning.allowedClocks ( i ).loKhz ), yOf ( anchors[ i ].uv ) ) );

			if ( const auto geometry = path ( outline, true ) )
				target->FillGeometry ( geometry.Get (), fill ( color::accent, 0.10f ) );
		}

		[[ nodiscard ]] Rect pillArea ( const std::wstring& string, float centerX, float centerY ) const
		{
			const auto	w = textWidth ( fontSmall.Get (), string ) + 14.0f;
			return { centerX - w * 0.5f, centerY - 10.0f, centerX + w * 0.5f, centerY + 10.0f };
		}

		void pill ( const std::wstring& string, const Rect& area, uint32_t rgb )
		{
			target->FillRoundedRectangle ( D2D1::RoundedRect ( area.d2d (), 10.0f, 10.0f ), fill ( rgb ) );
			text ( string, area, fontSmall.Get (), color::window, DWRITE_TEXT_ALIGNMENT_CENTER );
		}

		void drawHeader ()
		{
			const auto	isDirty = tuning.isDirty ();
			const auto	isOffStock = tuning.isOffStock ();

			const auto	chipText = isDirty ? L"Not applied" : isOffStock ? L"Active" : L"Stock";
			const auto	chipColor = isDirty ? color::warning : isOffStock ? color::good : color::dim;
			const auto	chipWidth = textWidth ( fontBody.Get (), chipText ) + 34.0f;
			const auto	chip = Rect { width - 28.0f - chipWidth, 20.0f, width - 28.0f, 46.0f };

			target->DrawRoundedRectangle ( D2D1::RoundedRect ( chip.d2d (), 13.0f, 13.0f ), fill ( chipColor, 0.6f ) );
			target->FillEllipse ( D2D1::Ellipse ( D2D1::Point2F ( chip.left + 14.0f, 33.0f ), 4.0f, 4.0f ), fill ( chipColor ) );
			text ( chipText, { chip.left + 24.0f, chip.top, chip.right, chip.bottom }, fontBody.Get (), chipColor );

			text ( tuning.gpuName (), { 28.0f, 18.0f, chip.left - 16.0f, 48.0f }, fontTitle.Get (), color::text );

			const auto	line = Rect { 28.0f, 50.0f, width - 28.0f, 74.0f };

			if ( ! tuning.message ().empty () )
			{
				text ( tuning.message (), line, fontBody.Get (), color::bad );
				return;
			}

			const auto&	anchors = tuning.anchors ();
			const auto	cap = tuning.cap ();
			const auto	targetKhz = tuning.targetKhz ();
			const auto	stockKhz = anchors[ cap ].stockKhz;

			auto	summary = mv ( capUv () ) + L" mV cap at " + mhz ( targetKhz ) + L" MHz.  Stock at this voltage: " + mhz ( stockKhz ) + L" MHz ("
							  + signedMhz ( targetKhz - stockKhz ) + L").";

			if ( const auto same = curve::stockIndexFor ( anchors, targetKhz ); same < anchors.size () && same > cap )
				summary += L"  Stock needs " + mv ( anchors[ same ].uv ) + L" mV for this clock (-" + mv ( anchors[ same ].uv - capUv () ) + L" mV).";

			text ( summary, line, fontBody.Get (), color::dim );
		}

		void drawGrid ()
		{
			const auto&	anchors = tuning.anchors ();

			for ( auto khz = 500'000; khz < maxKhz; khz += 500'000 )
			{
				const auto	x = std::floor ( xOf ( khz ) ) + 0.5f;
				target->DrawLine ( D2D1::Point2F ( x, plot.top ), D2D1::Point2F ( x, plot.bottom ), fill ( color::grid ) );
				text ( mhz ( khz ), { x - 30.0f, plot.bottom + 6.0f, x + 30.0f, plot.bottom + 26.0f }, fontSmall.Get (), color::dim, DWRITE_TEXT_ALIGNMENT_CENTER );
			}

			for ( auto uv = ( anchors.front ().uv / 50'000 + 1 ) * 50'000; uv < anchors.back ().uv; uv += 50'000 )
			{
				const auto	y = std::floor ( yOf ( uv ) ) + 0.5f;
				target->DrawLine ( D2D1::Point2F ( plot.left, y ), D2D1::Point2F ( plot.right, y ), fill ( color::grid ) );
				text ( mv ( uv ), { 0.0f, y - 10.0f, plot.left - 10.0f, y + 10.0f }, fontSmall.Get (), color::dim, DWRITE_TEXT_ALIGNMENT_TRAILING );
			}

			text ( L"mV", { 0.0f, plot.top - 26.0f, plot.left - 10.0f, plot.top - 6.0f }, fontSmall.Get (), color::dim, DWRITE_TEXT_ALIGNMENT_TRAILING );
			text ( L"MHz", { plot.right - 40.0f, plot.bottom + 6.0f, plot.right, plot.bottom + 26.0f }, fontSmall.Get (), color::dim, DWRITE_TEXT_ALIGNMENT_TRAILING );
		}

		void drawPlot ()
		{
			target->FillRoundedRectangle ( D2D1::RoundedRect ( plot.d2d (), 6.0f, 6.0f ), fill ( color::plot ) );
			drawGrid ();

			const auto	handleX = xOf ( tuning.targetKhz () );
			const auto	handleY = yOf ( capUv () );
			const auto	isDirty = tuning.isDirty ();

			target->PushAxisAlignedClip ( plot.d2d (), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE );

			// Voltages the card no longer uses
			if ( handleY > plot.top + 1.0f )
			{
				target->FillRectangle ( D2D1::RectF ( plot.left, plot.top, plot.right, handleY ), fill ( color::black, 0.30f ) );

				if ( handleY - plot.top > 40.0f )
					text ( L"above the cap: not used", { plot.left + 12.0f, handleY - 30.0f, plot.right - 12.0f, handleY - 8.0f }, fontSmall.Get (), color::dim,
						   DWRITE_TEXT_ALIGNMENT_TRAILING );
			}

			drawAllowedArea ();

			const auto&	anchors = tuning.anchors ();
			const auto&	planned = tuning.planned ();

			polyline ( curvePoints ( [ & ] ( size_t i ) { return anchors[ i ].stockKhz; } ), color::stock, 1.5f, strokeRound.Get () );

			if ( isDirty && tuning.isOffStock () )
				polyline ( curvePoints ( [ & ] ( size_t i ) { return anchors[ i ].liveKhz; } ), color::live, 1.5f, strokeDashed.Get () );

			polyline ( curvePoints ( [ & ] ( size_t i ) { return planned[ i ]; } ), isDirty ? color::accent : color::good, 2.5f, strokeRound.Get () );

			target->DrawLine ( D2D1::Point2F ( handleX, handleY ), D2D1::Point2F ( handleX, plot.bottom ), fill ( color::accent, 0.55f ), 1.0f, strokeDashed.Get () );
			target->DrawLine ( D2D1::Point2F ( plot.left, handleY ), D2D1::Point2F ( handleX, handleY ), fill ( color::accent, 0.55f ), 1.0f, strokeDashed.Get () );

			target->PopAxisAlignedClip ();

			const auto	center = D2D1::Point2F ( handleX, handleY );

			if ( hot == Hot::handle || isDragging )
				target->FillEllipse ( D2D1::Ellipse ( center, handleGrab, handleGrab ), fill ( color::accent, 0.18f ) );

			target->FillEllipse ( D2D1::Ellipse ( center, handleRadius, handleRadius ), fill ( color::window ) );
			target->DrawEllipse ( D2D1::Ellipse ( center, handleRadius, handleRadius ), fill ( color::accent ), 2.5f );

			const auto	clockLabel = mhz ( tuning.targetKhz () ) + L" MHz";
			const auto	voltageLabel = mv ( capUv () );

			pill ( clockLabel, pillArea ( clockLabel, std::clamp ( handleX, plot.left + 40.0f, plot.right - 40.0f ), plot.bottom + 16.0f ), color::accent );

			// Right-aligned, so its text ends where the axis numbers end and covers the one at its height
			auto		voltageArea = pillArea ( voltageLabel, 0.0f, std::clamp ( handleY, plot.top + 10.0f, plot.bottom - 10.0f ) );
			const auto	shift = plot.left - 3.0f - voltageArea.right;
			voltageArea.left += shift;
			voltageArea.right += shift;
			pill ( voltageLabel, voltageArea, color::accent );

			drawLegend ( isDirty );
		}

		void drawLegend ( bool isDirty )
		{
			auto		x = plot.left + 16.0f;
			const auto	y = plot.top + 20.0f;

			const auto	entry = [ & ] ( const wchar_t* label, uint32_t rgb, ID2D1StrokeStyle* style )
			{
				target->DrawLine ( D2D1::Point2F ( x, y ), D2D1::Point2F ( x + 20.0f, y ), fill ( rgb ), 2.0f, style );

				const auto	w = textWidth ( fontSmall.Get (), label );
				text ( label, { x + 26.0f, y - 10.0f, x + 26.0f + w, y + 10.0f }, fontSmall.Get (), color::dim );
				x += 26.0f + w + 18.0f;
			};

			entry ( L"Stock", color::stock, strokeRound.Get () );

			if ( isDirty && tuning.isOffStock () )
				entry ( L"In the driver now", color::live, strokeDashed.Get () );

			entry ( isDirty ? L"New" : L"Applied", isDirty ? color::accent : color::good, strokeRound.Get () );
		}

		void drawField ( const Rect& area, Focus field, const std::wstring& value )
		{
			const auto	isFocused = focus == field;
			const auto	isHovered = hot == ( field == Focus::voltage ? Hot::voltage : Hot::clock );
			const auto&	shown = isFocused ? editText : value;
			const auto	shape = D2D1::RoundedRect ( area.d2d (), 5.0f, 5.0f );

			target->FillRoundedRectangle ( shape, fill ( color::control ) );
			target->DrawRoundedRectangle ( shape, fill ( isFocused ? color::accent : isHovered ? color::dim : color::outline ), isFocused ? 1.5f : 1.0f );

			const auto	w = textWidth ( fontBody.Get (), shown );
			const auto	centerX = ( area.left + area.right ) * 0.5f;

			if ( isFocused && isEditFresh )
				target->FillRectangle ( D2D1::RectF ( centerX - w * 0.5f - 2.0f, area.top + 6.0f, centerX + w * 0.5f + 2.0f, area.bottom - 6.0f ),
										fill ( color::accent, 0.35f ) );

			text ( shown, area, fontBody.Get (), color::text, DWRITE_TEXT_ALIGNMENT_CENTER );

			if ( isFocused && ! isEditFresh )
			{
				const auto	caretX = centerX + w * 0.5f + 1.5f;
				target->DrawLine ( D2D1::Point2F ( caretX, area.top + 8.0f ), D2D1::Point2F ( caretX, area.bottom - 8.0f ), fill ( color::text ) );
			}
		}

		void drawButton ( const Rect& area, const wchar_t* label, Hot id, bool isEnabled, bool isPrimary )
		{
			const auto	isHovered = isEnabled && hot == id;
			const auto	isDown = isHovered && pressed == id;
			const auto	shape = D2D1::RoundedRect ( area.d2d (), 5.0f, 5.0f );

			if ( isPrimary && isEnabled )
			{
				target->FillRoundedRectangle ( shape, fill ( color::accent, isDown ? 0.75f : isHovered ? 1.0f : 0.9f ) );
				text ( label, area, fontBody.Get (), color::window, DWRITE_TEXT_ALIGNMENT_CENTER );
				return;
			}

			target->FillRoundedRectangle ( shape, fill ( color::control, isDown ? 0.6f : 1.0f ) );
			target->DrawRoundedRectangle ( shape, fill ( isHovered ? color::dim : color::outline ) );
			text ( label, area, fontBody.Get (), isEnabled ? color::text : color::outline, DWRITE_TEXT_ALIGNMENT_CENTER );
		}

		void drawCheckbox ()
		{
			const auto	box = D2D1::RoundedRect ( checkbox.d2d (), 4.0f, 4.0f );

			if ( tuning.isLogonTaskEnabled () )
			{
				target->FillRoundedRectangle ( box, fill ( color::accent ) );

				const auto	tick = fill ( color::window );
				target->DrawLine ( D2D1::Point2F ( checkbox.left + 4.5f, checkbox.top + 9.5f ), D2D1::Point2F ( checkbox.left + 7.5f, checkbox.top + 12.5f ), tick, 2.0f,
								   strokeRound.Get () );
				target->DrawLine ( D2D1::Point2F ( checkbox.left + 7.5f, checkbox.top + 12.5f ), D2D1::Point2F ( checkbox.left + 13.5f, checkbox.top + 5.5f ), tick, 2.0f,
								   strokeRound.Get () );
			}
			else
			{
				target->FillRoundedRectangle ( box, fill ( color::control ) );
				target->DrawRoundedRectangle ( box, fill ( hot == Hot::checkbox ? color::dim : color::outline ) );
			}

			text ( L"Apply at logon", labelCheckbox, fontBody.Get (), color::text );
		}

		void drawBar ()
		{
			const auto	top = std::floor ( height - barHeight ) + 0.5f;
			target->DrawLine ( D2D1::Point2F ( 0.0f, top ), D2D1::Point2F ( width, top ), fill ( color::grid ) );

			text ( L"Voltage cap", labelVoltage, fontBody.Get (), color::dim );
			drawField ( fieldVoltage, Focus::voltage, mv ( capUv () ) );
			text ( L"mV", unitVoltage, fontBody.Get (), color::dim );

			text ( L"Clock", labelClock, fontBody.Get (), color::dim );
			drawField ( fieldClock, Focus::clock, mhz ( tuning.targetKhz () ) );
			text ( L"MHz", unitClock, fontBody.Get (), color::dim );

			drawCheckbox ();

			if ( tuning.hasQuietPreset () )
				drawButton ( buttonQuiet, L"Quiet", Hot::quiet, true, false );

			drawButton ( buttonReset, L"Reset to stock", Hot::reset, tuning.isOffStock (), false );
			drawButton ( buttonApply, L"Apply", Hot::apply, tuning.isDirty (), true );
		}

		void paint ()
		{
			if ( ! target )
			{
				auto	client = RECT {};
				GetClientRect ( handle, &client );

				const auto	properties = D2D1::HwndRenderTargetProperties ( handle, D2D1::SizeU ( UINT32 ( client.right ), UINT32 ( client.bottom ) ) );
				if ( FAILED ( d2d->CreateHwndRenderTarget ( D2D1::RenderTargetProperties (), properties, target.GetAddressOf () ) )
					 || FAILED ( target->CreateSolidColorBrush ( D2D1::ColorF ( 0 ), brush.GetAddressOf () ) ) )
				{
					target.Reset ();
					return;
				}

				target->SetDpi ( dpi, dpi );
			}

			layout ();

			target->BeginDraw ();
			target->Clear ( D2D1::ColorF ( color::window ) );

			drawHeader ();
			drawPlot ();
			drawBar ();

			if ( target->EndDraw () == HRESULT ( D2DERR_RECREATE_TARGET ) )
			{
				brush.Reset ();
				target.Reset ();
				repaint ();
			}
		}

		void repaint ()
		{
			InvalidateRect ( handle, nullptr, FALSE );
		}

		//-------------------------------------------------------------------------
		// Input

		void mouseMove ( float x, float y )
		{
			if ( isDragging )
			{
				const auto	cap = curve::nearestAnchor ( tuning.anchors (), uvAt ( y + dragOffsetY ) );
				const auto	khz = khzAt ( x + dragOffsetX );

				tuning.setHandle ( cap, ( khz + dragStepKhz / 2 ) / dragStepKhz * dragStepKhz );
				repaint ();
				return;
			}

			if ( const auto now = hitTest ( x, y ); now != hot )
			{
				hot = now;
				repaint ();
			}

			auto	track = TRACKMOUSEEVENT {};
			track.cbSize = sizeof ( track );
			track.dwFlags = TME_LEAVE;
			track.hwndTrack = handle;
			TrackMouseEvent ( &track );
		}

		void mouseDown ( float x, float y )
		{
			const auto	hit = hitTest ( x, y );
			const auto	wanted = hit == Hot::voltage ? Focus::voltage : hit == Hot::clock ? Focus::clock : Focus::none;

			if ( focus != wanted )
				commitEdit ( false );

			pressed = hit;

			if ( hit == Hot::handle )
			{
				isDragging = true;
				dragOffsetX = xOf ( tuning.targetKhz () ) - x;
				dragOffsetY = yOf ( capUv () ) - y;
				SetCapture ( handle );
			}
			else if ( wanted != Focus::none && focus != wanted )
				beginEdit ( wanted );

			repaint ();
		}

		void mouseUp ( float x, float y )
		{
			if ( isDragging )
			{
				isDragging = false;
				ReleaseCapture ();
			}
			else if ( const auto hit = hitTest ( x, y ); hit == pressed )
			{
				if ( hit == Hot::checkbox )
					tuning.toggleLogonTask ();
				else if ( hit == Hot::quiet )
					tuning.applyQuietPreset ();
				else if ( hit == Hot::apply && tuning.isDirty () )
					tuning.apply ();
				else if ( hit == Hot::reset && tuning.isOffStock () )
					tuning.resetToStock ();
			}

			pressed = Hot::none;
			hot = hitTest ( x, y );
			repaint ();
		}

		void keyDown ( WPARAM key )
		{
			const auto	isFine = GetKeyState ( VK_SHIFT ) < 0;

			switch ( key )
			{
				case VK_ESCAPE:
					focus = Focus::none;
					break;

				case VK_RETURN:
					commitEdit ( false );
					break;

				// In a field: step its value; otherwise: move the cap
				case VK_UP:
				case VK_DOWN:
				{
					const auto	direction = key == VK_UP ? 1 : -1;

					if ( focus != Focus::none )
						step ( direction, isFine );
					else
						moveCap ( direction );
					break;
				}

				case VK_TAB:
				{
					const auto	next = focus == Focus::none ? Focus::voltage : focus == Focus::voltage ? Focus::clock : Focus::none;
					commitEdit ( false );

					if ( next != Focus::none )
						beginEdit ( next );
					break;
				}

				case VK_LEFT:
				case VK_RIGHT:
					if ( focus == Focus::none )
						tuning.setHandle ( tuning.cap (), tuning.targetKhz () + ( key == VK_RIGHT ? 1 : -1 ) * ( isFine ? fineStepKhz : dragStepKhz ) );
					break;

				case VK_BACK:
					if ( focus == Focus::none )
						break;

					if ( isEditFresh )
						editText.clear ();
					else if ( ! editText.empty () )
						editText.pop_back ();

					isEditFresh = false;
					break;

				default:
					return;
			}

			repaint ();
		}

		void character ( wchar_t c )
		{
			if ( focus == Focus::none || c < L'0' || c > L'9' )
				return;

			if ( isEditFresh )
				editText.clear ();

			isEditFresh = false;

			if ( editText.size () < maxFieldDigits )
				editText += c;

			repaint ();
		}

		const wchar_t* cursor () const
		{
			if ( hot == Hot::handle || isDragging )
				return IDC_SIZEALL;
			if ( hot == Hot::voltage || hot == Hot::clock )
				return IDC_IBEAM;

			return hot != Hot::none ? IDC_HAND : IDC_ARROW;
		}

		LRESULT onMessage ( UINT message, WPARAM wParam, LPARAM lParam )
		{
			const auto	x = float ( GET_X_LPARAM ( lParam ) ) * defaultDpi / dpi;
			const auto	y = float ( GET_Y_LPARAM ( lParam ) ) * defaultDpi / dpi;

			switch ( message )
			{
				case WM_CREATE:
					dpi = float ( GetDpiForWindow ( handle ) );
					return 0;

				case WM_SIZE:
					width = float ( LOWORD ( lParam ) ) * defaultDpi / dpi;
					height = float ( HIWORD ( lParam ) ) * defaultDpi / dpi;

					if ( target )
						target->Resize ( D2D1::SizeU ( LOWORD ( lParam ), HIWORD ( lParam ) ) );

					repaint ();
					return 0;

				case WM_DPICHANGED:
				{
					dpi = float ( HIWORD ( wParam ) );
					const auto*	suggested = reinterpret_cast<const RECT*> ( lParam );
					SetWindowPos ( handle, nullptr, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top,
								   SWP_NOZORDER | SWP_NOACTIVATE );

					if ( target )
						target->SetDpi ( dpi, dpi );
					return 0;
				}

				case WM_GETMINMAXINFO:
				{
					auto*	info = reinterpret_cast<MINMAXINFO*> ( lParam );
					info->ptMinTrackSize.x = MulDiv ( 980, int ( dpi ), 96 );
					info->ptMinTrackSize.y = MulDiv ( 560, int ( dpi ), 96 );
					return 0;
				}

				case WM_PAINT:
					paint ();
					ValidateRect ( handle, nullptr );
					return 0;

				case WM_ERASEBKGND:
					return 1;

				case WM_MOUSEMOVE:
					mouseMove ( x, y );
					return 0;

				case WM_LBUTTONDOWN:
					mouseDown ( x, y );
					return 0;

				case WM_LBUTTONUP:
					mouseUp ( x, y );
					return 0;

				case WM_KEYDOWN:
					keyDown ( wParam );
					return 0;

				case WM_CHAR:
					character ( wchar_t ( wParam ) );
					return 0;

				case WM_MOUSELEAVE:
					hot = Hot::none;
					repaint ();
					return 0;

				case WM_CAPTURECHANGED:
					isDragging = false;
					return 0;

				case WM_SETCURSOR:
					if ( LOWORD ( lParam ) != HTCLIENT )
						break;

					SetCursor ( LoadCursorW ( nullptr, cursor () ) );
					return TRUE;

				case updateMessage:
					if ( updater::Result ( wParam ) == updater::Result::installed )
						SetWindowTextW ( handle, titleUpdated );
					return 0;

				case WM_DESTROY:
					PostQuitMessage ( 0 );
					return 0;
			}

			return DefWindowProcW ( handle, message, wParam, lParam );
		}

		static LRESULT CALLBACK windowProc ( HWND window, UINT message, WPARAM wParam, LPARAM lParam )
		{
			if ( message == WM_NCCREATE )
			{
				auto*	self = static_cast<Window*> ( reinterpret_cast<const CREATESTRUCTW*> ( lParam )->lpCreateParams );
				self->handle = window;
				SetWindowLongPtrW ( window, GWLP_USERDATA, reinterpret_cast<LONG_PTR> ( self ) );
			}

			if ( auto* self = reinterpret_cast<Window*> ( GetWindowLongPtrW ( window, GWLP_USERDATA ) ); self != nullptr )
				return self->onMessage ( message, wParam, lParam );

			return DefWindowProcW ( window, message, wParam, lParam );
		}

		Tuning&	tuning;
		int		maxKhz = 1;

		Focus			focus = Focus::none;
		std::wstring	editText;
		bool			isEditFresh = false;

		Hot		hot = Hot::none;
		Hot		pressed = Hot::none;
		bool	isDragging = false;
		float	dragOffsetX = 0.0f;
		float	dragOffsetY = 0.0f;

		HWND	handle = nullptr;
		float	dpi = defaultDpi;
		float	width = 0.0f;
		float	height = 0.0f;
		Rect	plot;
		Rect	labelVoltage;
		Rect	fieldVoltage;
		Rect	unitVoltage;
		Rect	labelClock;
		Rect	fieldClock;
		Rect	unitClock;
		Rect	checkbox;
		Rect	checkboxHit;
		Rect	labelCheckbox;
		Rect	buttonQuiet;
		Rect	buttonReset;
		Rect	buttonApply;

		Microsoft::WRL::ComPtr<ID2D1Factory>			d2d;
		Microsoft::WRL::ComPtr<IDWriteFactory>			dwrite;
		Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget>	target;
		Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>	brush;
		Microsoft::WRL::ComPtr<ID2D1StrokeStyle>		strokeRound;
		Microsoft::WRL::ComPtr<ID2D1StrokeStyle>		strokeDashed;
		Microsoft::WRL::ComPtr<IDWriteTextFormat>		fontTitle;
		Microsoft::WRL::ComPtr<IDWriteTextFormat>		fontBody;
		Microsoft::WRL::ComPtr<IDWriteTextFormat>		fontSmall;
	};
}
//-----------------------------------------------------------------------------

namespace editorWindow
{
	int run ( Tuning& tuning )
	{
		auto	window = Window ( tuning );
		if ( ! window.create () )
		{
			MessageBoxW ( nullptr, L"The editor window could not be created.", L"ultraUnderVolt", MB_ICONERROR | MB_OK );
			return 1;
		}

		auto	message = MSG {};
		while ( GetMessageW ( &message, nullptr, 0, 0 ) > 0 )
		{
			TranslateMessage ( &message );
			DispatchMessageW ( &message );
		}

		return 0;
	}
}
//-----------------------------------------------------------------------------
