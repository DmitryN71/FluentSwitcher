// tools\test_mousecursor.cmd: the text pointer with a flag (src\MouseCursor.h) without touching the real one - Windows'
// text pointer is read, the flags of ru and en (Flagpack, Waving) are put on it, and the pointers are drawn on white and
// on dark, six times bigger, into one picture: %TEMP%\SimpleSwitcher-test\mouse-cursors.png.
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include "MouseCursor.h"
#include "utils/LetterIcons.h"
#include "utils/CapsArrow.h"

#include <cstdio>
#include <string>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

static int failed = 0;
static void Check(const char* what, bool ok) {
	printf("%s %s\n", ok ? "ok    " : "FAILED", what);
	if (!ok) failed++;
}

static ComPtr<IWICImagingFactory> Wic() {
	static ComPtr<IWICImagingFactory> f;
	if (!f) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
	return f;
}

static bool LoadPng(const std::wstring& path, std::vector<unsigned char>& rgba, int& w, int& h) {
	ComPtr<IWICBitmapDecoder> d;
	if (FAILED(Wic()->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)))
		return false;
	ComPtr<IWICBitmapFrameDecode> frame;
	ComPtr<IWICFormatConverter> conv;
	if (FAILED(d->GetFrame(0, &frame)) || FAILED(Wic()->CreateFormatConverter(&conv)) ||
	    FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
	                            WICBitmapPaletteTypeCustom)))
		return false;
	UINT uw = 0, uh = 0;
	conv->GetSize(&uw, &uh);
	w = (int)uw;
	h = (int)uh;
	rgba.resize((size_t)w * h * 4);
	return SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data()));
}

static bool SavePng(const std::wstring& path, const std::vector<uint32_t>& bgra, int w, int h) {
	ComPtr<IWICStream> stream;
	ComPtr<IWICBitmapEncoder> enc;
	ComPtr<IWICBitmapFrameEncode> frame;
	if (FAILED(Wic()->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
	    FAILED(Wic()->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) ||
	    FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) || FAILED(enc->CreateNewFrame(&frame, nullptr)) ||
	    FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(w, h)))
		return false;
	WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
	frame->SetPixelFormat(&fmt);
	return SUCCEEDED(frame->WritePixels(h, w * 4, (UINT)(bgra.size() * 4), (BYTE*)bgra.data())) &&
		SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

// The pointer drawn by Windows on a background (0xRRGGBB), w x h.
static std::vector<uint32_t> Draw(HCURSOR cursor, int w, int h, uint32_t back) {
	HDC screen = GetDC(nullptr);
	HDC mem = CreateCompatibleDC(screen);
	BITMAPINFO bi{};
	bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
	void* bits = nullptr;
	HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	auto* px = (uint32_t*)bits;
	for (int i = 0; i < w * h; i++) px[i] = back;
	HGDIOBJ old = SelectObject(mem, bmp);
	DrawIconEx(mem, 0, 0, cursor, w, h, 0, nullptr, DI_NORMAL);
	SelectObject(mem, old);
	std::vector<uint32_t> out(px, px + (size_t)w * h);
	DeleteObject(bmp);
	DeleteDC(mem);
	ReleaseDC(nullptr, screen);
	for (auto& p : out) p |= 0xFF000000;
	return out;
}

int main(int argc, char** argv) {
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	const std::wstring out = std::wstring(temp) + L"SimpleSwitcher-test";
	CreateDirectoryW(out.c_str(), nullptr);

	// --current: the text pointer Windows has now (FluentSwitcher may have put its own), as a DPI-aware program sees it -
	// its size and kind, drawn as it is and at 1.5 and 2 times its size (as Windows draws it on a scaled screen).
	if (argc > 1 && strcmp(argv[1], "--current") == 0) {
		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
		HCURSOR c = LoadCursorW(nullptr, IDC_IBEAM);
		MouseCursor::Picture p;
		Check("the text pointer now is read", MouseCursor::Capture(c, p));
		printf("       %dx%d, hot spot %d,%d, %s; system metrics %dx%d, dpi %u\n", p.w, p.h, p.hotX, p.hotY,
		       p.mono ? "one color" : p.alpha ? "with alpha" : "colors", GetSystemMetrics(SM_CXCURSOR),
		       GetSystemMetrics(SM_CYCURSOR), GetDpiForSystem());
		const int zoom = 6;
		std::vector<std::vector<uint32_t>> row;
		int rowH = 0, rowW = 0;
		for (double scale : { 1.0, 1.5, 2.0 })
			for (uint32_t back : { 0xFFFFFFu, 0x202020u }) {
				const int w = (int)std::lround(p.w * scale), h = (int)std::lround(p.h * scale);
				const auto px = Draw(c, w, h, back);
				const int cw = w * zoom / 2, ch = h * zoom / 2; // 3 times bigger: the 2x picture is big enough
				std::vector<uint32_t> big((size_t)cw * ch);
				for (int y = 0; y < ch; y++)
					for (int x = 0; x < cw; x++) big[(size_t)y * cw + x] = px[(size_t)(y * 2 / zoom) * w + x * 2 / zoom];
				rowH = (std::max)(rowH, ch);
				rowW += cw + 8;
				row.push_back(std::move(big));
				row.push_back({ (uint32_t)cw, (uint32_t)ch });
			}
		std::vector<uint32_t> sheet((size_t)(rowW + 8) * (rowH + 16), 0xFF808080);
		int x0 = 8;
		for (size_t k = 0; k < row.size(); k += 2) {
			const int cw = (int)row[k + 1][0], ch = (int)row[k + 1][1];
			for (int y = 0; y < ch; y++) memcpy(&sheet[(size_t)(8 + y) * (rowW + 8) + x0], &row[k][(size_t)y * cw], cw * 4);
			x0 += cw + 8;
		}
		const std::wstring path = out + L"\\mouse-cursor-now.png";
		Check("the picture is saved", SavePng(path, sheet, rowW + 8, rowH + 16));
		printf("       %ls\n", path.c_str());
		return failed ? 1 : 0;
	}

	MouseCursor::Picture base;
	// Windows' own text pointer from its file: the system one may be FluentSwitcher's with a flag right now (LoadImage by
	// its number - the system one too).
	wchar_t win[MAX_PATH];
	GetWindowsDirectoryW(win, MAX_PATH);
	HCURSOR windows = LoadCursorFromFileW((std::wstring(win) + L"\\Cursors\\beam_r.cur").c_str());
	if (!windows) windows = LoadCursorW(nullptr, IDC_IBEAM);
	Check("the text pointer of Windows is read", MouseCursor::Capture(windows, base));
	printf("       %dx%d, hot spot %d,%d, %s\n", base.w, base.h, base.hotX, base.hotY,
	       base.mono ? "one color" : base.alpha ? "with alpha" : "colors");
	const MouseCursor::Picture argb = MouseCursor::Argb(base); // as the engine: a pointer with alpha
	Check("the pointer with alpha", argb.alpha && argb.w == base.w && argb.h == base.h);
	const int size = MouseCursor::FlagSize(argb);
	Check("there is room for the flag", size >= 6);
	printf("       flag %d px from x %d, %s\n", size, MouseCursor::Place(argb).left,
	       MouseCursor::Place(argb).below ? "below the beam" : "next to the beam");

	const int zoom = 6, cw = base.w * zoom, ch = base.h * zoom;
	std::vector<std::vector<uint32_t>> cells; // pairs: on white, on dark
	auto addRow = [&](HCURSOR c) {
		for (uint32_t back : { 0xFFFFFFu, 0x202020u }) {
			const auto px = Draw(c, base.w, base.h, back);
			std::vector<uint32_t> big((size_t)cw * ch);
			for (int y = 0; y < ch; y++)
				for (int x = 0; x < cw; x++) big[(size_t)y * cw + x] = px[(size_t)(y / zoom) * base.w + x / zoom];
			cells.push_back(std::move(big));
		}
	};
	addRow(windows);

	const std::wstring flags = GetFileAttributesW(L"bin_files\\flags\\Flagpack") != INVALID_FILE_ATTRIBUTES
		? L"bin_files\\flags\\" : L"source\\SimpleSwitcher\\bin_files\\flags\\";
	for (const wchar_t* set : { L"Flagpack", L"Waving" }) {
		for (const wchar_t* lang : { L"ru", L"en" }) {
			// The smallest picture not smaller than the flag (as IconMgr::GetImage: the nearest).
			std::vector<unsigned char> rgba;
			int w = 0, h = 0;
			const std::wstring file = std::wstring(lang) == L"en" ? L"us" : lang; // английский - американский флаг
			for (int s = 16; s <= 64 && rgba.empty(); s += 4)
				if (s >= size) LoadPng(flags + set + L"\\" + lang + L"\\" + file + std::to_wstring(s) + L".png", rgba, w, h);
			std::string name = std::string(set, set + wcslen(set)) + " " + std::string(lang, lang + wcslen(lang));
			Check((name + ": the flag picture").c_str(), !rgba.empty());
			if (rgba.empty()) continue;
			HCURSOR c = MouseCursor::Compose(argb, MouseCursor::Scaled(rgba.data(), w, h, size), size);
			Check((name + ": the pointer is made").c_str(), c != nullptr);
			if (!c) continue;
			ICONINFO ii{};
			const bool info = GetIconInfo(c, &ii);
			Check((name + ": a pointer with the same hot spot").c_str(),
			      info && !ii.fIcon && (int)ii.xHotspot == base.hotX && (int)ii.yHotspot == base.hotY);
			if (info) {
				DeleteObject(ii.hbmMask);
				if (ii.hbmColor) DeleteObject(ii.hbmColor);
			}
			addRow(c);
			DestroyCursor(c);
		}
	}

	// The letters on a dark badge (LetterIcons, as IconMgr::GetImage for "Letters": size x three quarters of it).
	for (const wchar_t* text : { L"EN", L"RU", L"EN2", L"RU2" }) {
		// "EN2", "RU2": drawn twice as big and made smaller (as the engine does for the pointer).
		const bool twice = wcslen(text) == 3;
		const int k = twice ? 2 : 1;
		const auto pic = LetterIcons::Render(std::wstring(text, 2), size * k, (int)std::lround(size * k * 0.75),
		                                     LetterIcons::Style::Badge, true, false);
		const std::string name = std::string("Letters ") + (text[0] == L'E' ? "EN" : "RU") + (twice ? " (twice as big)" : "");
		Check((name + ": the picture").c_str(), !pic.rgba.empty());
		if (pic.rgba.empty()) continue;
		HCURSOR c = MouseCursor::Compose(argb, MouseCursor::Scaled(pic.rgba.data(), pic.width, pic.height, size), size);
		Check((name + ": the pointer is made").c_str(), c != nullptr);
		if (!c) continue;
		addRow(c);
		DestroyCursor(c);
	}

	// CapsLock: a red arrow left of the beam (CapsArrow.h, as MouseFlag::Make; the flag stays as big - not in its square),
	// in the middle of the flag's height, the beam not touched. The Russian flag and the letters RU.
	{
		std::vector<unsigned char> rgba;
		int w = 0, h = 0;
		for (int s = 16; s <= 64 && rgba.empty(); s += 4)
			if (s >= size) LoadPng(flags + L"Flagpack\\ru\\ru" + std::to_wstring(s) + L".png", rgba, w, h);
		const auto letters = LetterIcons::Render(L"RU", size * 2, (int)std::lround(size * 2 * 0.75), LetterIcons::Style::Badge,
		                                         true, false);
		struct Case { const char* name; std::vector<uint32_t> flag; };
		const Case cases[] = { { "CapsLock, Flagpack ru", rgba.empty() ? std::vector<uint32_t>() : MouseCursor::Scaled(rgba.data(), w, h, size) },
		                       { "CapsLock, letters RU", MouseCursor::Scaled(letters.rgba.data(), letters.width, letters.height, size) } };
		const MouseCursor::Box beam = MouseCursor::Drawn(argb);
		for (const Case& one : cases) {
			const int body = MouseCursor::FlagBody(one.flag, size);
			MouseCursor::Arrow arrow;
			arrow.h = CapsArrow::Height(body);
			arrow.gap = CapsArrow::Gap(body);
			const auto pic = CapsArrow::Draw(arrow.h, arrow.w);
			arrow.argb.resize((size_t)arrow.w * arrow.h);
			for (size_t i = 0; i < arrow.argb.size(); i++)
				arrow.argb[i] = (uint32_t)pic[i * 4 + 3] << 24 | (uint32_t)pic[i * 4] << 16 | (uint32_t)pic[i * 4 + 1] << 8 | pic[i * 4 + 2];
			HCURSOR c = body ? MouseCursor::Compose(argb, one.flag, size, 100, &arrow) : nullptr;
			Check((std::string(one.name) + ": the pointer is made").c_str(), c != nullptr);
			if (!c) continue;
			// Where the red points are, drawn on white: all left of the beam, the arrow as tall as made.
			const auto px = Draw(c, base.w, base.h, 0xFFFFFF);
			int left = base.w, right = -1, top = base.h, bottom = -1;
			for (int y = 0; y < base.h; y++)
				for (int x = 0; x < base.w; x++) {
					const uint32_t p = px[(size_t)y * base.w + x];
					const int r = p >> 16 & 0xFF, g = p >> 8 & 0xFF, b = p & 0xFF;
					if (std::abs(r - 0xd1) <= 6 && std::abs(g - 0x34) <= 6 && std::abs(b - 0x38) <= 6 && x < beam.left) {
						left = (std::min)(left, x), right = (std::max)(right, x);
						top = (std::min)(top, y), bottom = (std::max)(bottom, y);
					}
				}
			printf("       arrow %dx%d, red at x %d-%d, y %d-%d; the beam from x %d\n", arrow.w, arrow.h, left, right, top,
			       bottom, beam.left);
			Check((std::string(one.name) + ": the arrow left of the beam, past a gap").c_str(),
			      right >= 0 && right < beam.left - arrow.gap + 1 && bottom - top + 2 >= arrow.h);
			addRow(c);
			DestroyCursor(c);
		}
	}

	// An inverting beam, as Windows' own text pointer (beam_r.cur above has black and white points of its own): black, with a
	// rim of white (MouseCursor::kRim; at half in 1.5.14-test7 it was hardly seen on dark - Dmitry, 17.10.2026).
	{
		MouseCursor::Picture inv;
		inv.w = base.w;
		inv.h = base.h;
		inv.mono = true;
		inv.color.assign((size_t)inv.w * inv.h, 0);
		inv.andMask.assign((size_t)inv.w * inv.h, 1);
		for (int y = 2; y <= 17; y++) inv.color[(size_t)y * inv.w + 8] = 0xFFFFFF; // AND 1, XOR 1 - inverts
		const MouseCursor::Picture soft = MouseCursor::Argb(inv);
		const int fs = MouseCursor::FlagSize(soft);
		HCURSOR c = fs > 0 ? MouseCursor::Compose(soft, std::vector<uint32_t>((size_t)fs * fs, 0xFFC02020), fs) : nullptr;
		Check("inverting beam: the pointer is made", c != nullptr);
		if (c) {
			const auto dark = Draw(c, base.w, base.h, 0x202020), light = Draw(c, base.w, base.h, 0xFFFFFF);
			const uint32_t beam = dark[10 * base.w + 8] & 0xFFFFFF, rim = dark[10 * base.w + 9] & 0xFFFFFF;
			const uint32_t r = rim & 0xFF;
			printf("       beam %06X, rim on dark %06X, on white %06X\n", beam, rim, light[10 * base.w + 9] & 0xFFFFFF);
			Check("inverting beam: black", beam == 0);
			Check("inverting beam: the rim white on dark", r == 0xFF);
			Check("inverting beam: the rim white on white", (light[10 * base.w + 9] & 0xFFFFFF) == 0xFFFFFF);
			// The engine keeps the pointer it made and gives Windows a copy (MouseFlag::Made, review 18.10.2026).
			HCURSOR copy = CopyCursor(c);
			ICONINFO a{}, b{};
			const bool infos = copy && GetIconInfo(c, &a) && GetIconInfo(copy, &b);
			Check("a copy: the same hot spot", infos && a.xHotspot == b.xHotspot && a.yHotspot == b.yHotspot);
			Check("a copy: the same picture", copy && Draw(copy, base.w, base.h, 0x202020) == dark &&
			      Draw(copy, base.w, base.h, 0xFFFFFF) == light);
			for (ICONINFO* ii : { &a, &b }) {
				if (ii->hbmMask) DeleteObject(ii->hbmMask);
				if (ii->hbmColor) DeleteObject(ii->hbmColor);
			}
			if (copy) DestroyCursor(copy);
			addRow(c);
			DestroyCursor(c);
		}
	}

	// One picture: rows - Windows' pointer, Flagpack ru, en, Waving ru, en, letters EN, RU, CapsLock with the flag and the
	// letters, an inverting beam; on white and on dark.
	const int rows = (int)cells.size() / 2, gap = 8, sw = 2 * cw + 3 * gap, sh = rows * ch + (rows + 1) * gap;
	std::vector<uint32_t> sheet((size_t)sw * sh, 0xFF808080);
	for (int r = 0; r < rows; r++)
		for (int c = 0; c < 2; c++)
			for (int y = 0; y < ch; y++)
				memcpy(&sheet[(size_t)(gap + r * (ch + gap) + y) * sw + gap + c * (cw + gap)], &cells[r * 2 + c][(size_t)y * cw],
				       cw * 4);
	const std::wstring path = out + L"\\mouse-cursors.png";
	Check("the picture is saved", SavePng(path, sheet, sw, sh));
	printf("       %ls\n", path.c_str());
	printf(failed ? "\n%d FAILED\n" : "\nall passed\n", failed);
	return failed ? 1 : 0;
}
