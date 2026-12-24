#include "plugin_main.cpp"
#undef NDEBUG
#include <cassert>

// Run with the OBS Qt runtime and its minimal platform plugin, without a live account.
int main(int argc, char **argv) {
	auto widgets = LoadLibraryW(L"Qt6Widgets.dll");
	auto gui = GetModuleHandleW(L"Qt6Gui.dll");
	assert(widgets && gui && g_qt.Init());
	auto init = (void *(*)(void *, int &, char **, int))GetProcAddress(widgets, "??0QApplication@@QEAA@AEAHPEAPEADH@Z");
	auto grab = (void (*)(void *, void *, int *))GetProcAddress(widgets, "?grab@QWidget@@QEAA?AVQPixmap@@AEBVQRect@@@Z");
	auto image = (void (*)(void *, void *))GetProcAddress(gui, "?toImage@QPixmap@@QEBA?AVQImage@@XZ");
	auto width = (int (*)(void *))GetProcAddress(gui, "?width@QImage@@QEBAHXZ");
	auto height = (int (*)(void *))GetProcAddress(gui, "?height@QImage@@QEBAHXZ");
	assert(init && grab && image && width && height);
	alignas(16) unsigned char app[1024]{};
	init(app, argc, argv, 0x060000);
	g_api.obs_frontend_get_main_window = []() -> void * { return nullptr; };
	BiliState state;
	EnsureQtDialogCreated(&state);
	assert(state.dialog);
	g_qt.QWidget_show(state.dialog);
	auto capture = [&](void *widget) {
		int rect[] = {0, 0, -2, -2};
		alignas(16) unsigned char pix[64]{}, img[64]{};
		grab(widget, pix, rect);
		image(pix, img);
		int w = width(img), h = height(img);
		printf("%dx%d\n", w, h);
		assert(w > 0 && h > 0);
		if (widget == state.dialog) assert(h < 500);
		auto *data = g_qt.QImage_bits(img);
		std::vector<uint8_t> result(data, data + w*h*4);
		g_qt.QImage_dtor(img);
		g_qt.QPixmap_dtor(pix);
		return result;
	};
	for (auto mode : {UiMode::LoginQr, UiMode::FaceAuthQr}) {
		state.mode = UiMode::Settings;
		UpdateViewMode(&state);
		state.mode = mode;
		UpdateViewMode(&state);
		RenderQrToLabel(&state, "https://example.org/test-login");
		assert(state.hasQrImage);
		capture(state.dialog);
		auto before = capture(state.lblQrImage);
		std::vector<uint8_t> churn(220 * 220 * 4, 17);
		g_qt.QWidget_resize(state.dialog, 345, 375);
		assert(before == capture(state.lblQrImage));
	}
	state.tasks.Stop();
	puts("QR repaint OK");
}
