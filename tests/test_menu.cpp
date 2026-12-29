// tools\test_menu.cmd: pictures of the menu by the flag (src\libtools\utils\FluentMenu.h) without a window - the same
// drawing code into a bitmap, dark and light, 100 % and 150 %. No window appears; the corners, the frame and the
// shadow come from Windows (DWM) on the real menu, so here the menu is square.
#include <windows.h>
#include <wincodec.h>
#include "utils/FluentMenu.h"

#include <cstdio>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

static bool Render(const std::wstring& path, bool dark, UINT dpi, int hover, bool on, bool english) {
	FluentMenu::View v;
	v.title = L"FluentSwitcher 1.4.1";
	v.items = {
		{ .text = english ? L"Settings" : L"Настройки", .icon = 0xE713 },
		{ .text = english ? L"Enabled" : L"Включено", .icon = 0xE765, .toggle = true, .on = on },
		{ .separator = true },
		{ .text = english ? L"Exit" : L"Выход", .icon = 0xF3B1 },
	};
	v.dark = dark;
	v.win11 = true;
	v.accent = FluentMenu::Accent(dark, true);
	v.hover = hover;
	if (!v.Layout(FluentMenu::DWrite())) return false;
	const float s = dpi / 96.0f;
	const UINT w = (UINT)std::ceil(v.width * s), h = (UINT)std::ceil(v.height * s);
	ComPtr<IWICImagingFactory> wic;
	ComPtr<IWICBitmap> bmp;
	ComPtr<ID2D1RenderTarget> rt;
	if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
		FAILED(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp)))
		return false;
	const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), (float)dpi, (float)dpi);
	if (FAILED(FluentMenu::D2D()->CreateWicBitmapRenderTarget(bmp.Get(), props, &rt))) return false;
	rt->BeginDraw();
	rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
	v.Paint(rt.Get(), 96.0f / dpi);
	if (FAILED(rt->EndDraw())) return false;

	ComPtr<IWICStream> stream;
	ComPtr<IWICBitmapEncoder> enc;
	ComPtr<IWICBitmapFrameEncode> frame;
	WICPixelFormatGUID format = GUID_WICPixelFormat32bppPBGRA;
	return SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
		SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
		SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
		SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
		SUCCEEDED(frame->WriteSource(bmp.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

int main(int argc, char** argv) {
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	if (!FluentMenu::Factories()) {
		printf("no Direct2D\n");
		return 1;
	}
	wchar_t dir[MAX_PATH] = {};
	if (!GetEnvironmentVariableW(L"OUT", dir, MAX_PATH)) {
		GetTempPathW(MAX_PATH, dir);
		wcscat_s(dir, L"SimpleSwitcher-test");
		CreateDirectoryW(dir, nullptr);
	}
	int failed = 0;
	struct Shot { const wchar_t* name; bool dark; UINT dpi; int hover; bool on; bool english = false; };
	const Shot shots[] = {
		{ L"menu-dark-100.png", true, 96, 0, true },
		{ L"menu-light-100.png", false, 96, 1, true },
		{ L"menu-dark-150.png", true, 144, 3, false },
		{ L"menu-light-150.png", false, 144, -1, false },
		{ L"menu-dark-125-en.png", true, 120, -1, true, true }, // as on Dmitry's screen
	};
	for (const auto& s : shots) {
		const std::wstring path = std::wstring(dir) + L"\\" + s.name;
		const bool ok = Render(path, s.dark, s.dpi, s.hover, s.on, s.english);
		if (!ok) failed++;
		printf("%s %ls\n", ok ? "ok    " : "FAILED", path.c_str());
	}
	printf("taskbar %s, build %lu\n", FluentMenu::TaskbarDark() ? "dark" : "light", FluentMenu::Build());
	return failed;
}
