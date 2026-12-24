#include "plugin_main.cpp"
#undef NDEBUG
#include <cassert>
#include <tlhelp32.h>

static int ProcessThreads() {
	HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
	assert(snapshot != INVALID_HANDLE_VALUE);
	THREADENTRY32 entry{};
	entry.dwSize = sizeof(entry);
	int count = 0;
	if (Thread32First(snapshot, &entry)) {
		do {
			if (entry.th32OwnerProcessID == GetCurrentProcessId()) ++count;
		} while (Thread32Next(snapshot, &entry));
	}
	CloseHandle(snapshot);
	return count;
}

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
	int beforeThreads = ProcessThreads();
	BiliState state;
	printf("Additional threads before first request: %d\n", ProcessThreads() - beforeThreads);
	EnsureQtDialogCreated(&state);
	assert(state.dialog);
	g_qt.QWidget_show(state.dialog);
	assert(BiliApi::GetConfigPath() == "fixture.ini");
	g_st = &state;
	state.mode = UiMode::Settings;
	state.creds = {"fake", "test", "42"};
	UpdateViewMode(&state);
	for (bool enabled : {true, false}) {
		g_qt.QAbstractButton_click(state.linkStream);
		assert(state.creds.linked == enabled);
		BiliCredentials stored;
		assert(BiliApi::LoadCredentials(stored) && stored.linked == enabled);
	}
	assert(BiliApi::ClearCredentials());
	g_api.obs_frontend_streaming_active = [] { return false; };
	state.room.ok = true;
	state.room.room_id = 42;
	state.room.title = "old";
	g_qt.SetLineEditText(state.editTitle, "draft");
	state.backgroundFetch = true;
	auto *updated = new BiliRoomInfo(state.room);
	updated->live_status = 1;
	updated->title = "remote";
	MsgWndProc(nullptr, WM_BILI_ROOM_INFO_DONE, state.generation, (LPARAM)updated);
	assert(state.room.live_status == 1 && g_qt.GetLineEditText(state.editTitle) == "draft");
	MsgWndProc(nullptr, WM_BILI_ROOM_INFO_DONE, state.generation, (LPARAM)new BiliRoomInfo);
	assert(state.room.live_status == 1 && state.room.ok && state.syncFailed);
	MsgWndProc(nullptr, WM_BILI_ROOM_INFO_DONE, state.generation, (LPARAM)new BiliRoomInfo(state.room));
	assert(!state.syncFailed && g_qt.GetLineEditText(state.editTitle) == "draft");
	puts("Unified switch, persistence, sync and draft preservation OK");
	if (getenv("BILI_BENCH")) {
		LARGE_INTEGER freq, begin, end;
		QueryPerformanceFrequency(&freq);
		for (int round = 0; round < 3; ++round) {
			QueryPerformanceCounter(&begin);
			for (int i = 0; i < 10000; ++i)
				MsgWndProc(nullptr, WM_BILI_ROOM_INFO_DONE, state.generation,
				           (LPARAM)new BiliRoomInfo(state.room));
			QueryPerformanceCounter(&end);
			printf("10000 unchanged sync results: %.2f ms\n",
			       1000.0 * (end.QuadPart - begin.QuadPart) / freq.QuadPart);
		}
	}
	auto capture = [&](void *widget) {
		int rect[] = {0, 0, -2, -2};
		alignas(16) unsigned char pix[64]{}, img[64]{};
		grab(widget, pix, rect);
		image(pix, img);
		int w = width(img), h = height(img);
		printf("%dx%d\n", w, h);
		assert(w > 0 && h > 0);
		if (widget == state.editKey || widget == state.editServer) assert(h >= 32);
		if (widget == state.dialog) {
			bool settings = state.mode == UiMode::Settings;
			assert(w == (settings ? 520 : 380) && h == (settings ? 450 : 400));
		}
		auto *data = g_qt.QImage_bits(img);
		std::vector<uint8_t> result(data, data + w*h*4);
		g_qt.QImage_dtor(img);
		g_qt.QPixmap_dtor(pix);
		return result;
	};
	auto checkFixedSize = [&] {
		g_qt.QWidget_resize(state.dialog, 300, 300);
		capture(state.dialog);
		g_qt.QWidget_resize(state.dialog, 900, 800);
		capture(state.dialog);
	};
	for (auto mode : {UiMode::LoginQr, UiMode::FaceAuthQr}) {
		state.mode = UiMode::Settings;
		UpdateViewMode(&state);
		checkFixedSize();
		capture(state.editKey);
		capture(state.editServer);
		capture(state.linkStream);
		state.mode = mode;
		UpdateViewMode(&state);
		RenderQrToLabel(&state, "https://example.org/test-login");
		assert(state.hasQrImage);
		capture(state.dialog);
		auto before = capture(state.lblQrImage);
		std::vector<uint8_t> churn(220 * 220 * 4, 17);
		checkFixedSize();
		assert(before == capture(state.lblQrImage));
	}
	state.mode = UiMode::LoginQr;
	state.msgHwnd = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
	assert(state.msgHwnd);
	state.rtmpCode = "test-only";
	on_toggle_key_clicked(&state);
	assert(state.keyVisible);
	MsgWndProc(state.msgHwnd, WM_TIMER, TIMER_MASK, 0);
	assert(!state.keyVisible);
	on_toggle_key_clicked(&state);
	state.mode = UiMode::Settings;
	on_close_clicked(&state);
	assert(!state.keyVisible);
	g_qt.QWidget_show(state.dialog);
	state.mode = UiMode::LoginQr;
	state.currentQrKey = "retry";
	for (int i = 0; i < 3; ++i) {
		MsgWndProc(state.msgHwnd, WM_BILI_QR_POLL_DONE, state.generation, (LPARAM)new BiliQrPollResult);
		assert(state.currentQrKey.empty() == (i == 2));
	}
	puts("Key auto-mask, close and QR retry limit OK");
	state.currentQrKey = "hidden";
	g_qt.QWidget_hide(state.dialog);
	MsgWndProc(state.msgHwnd, WM_TIMER, TIMER_QR_POLL, 0);
	assert(state.currentQrKey.empty() && !state.polling && !state.hasQrImage);
	puts("Hidden QR polling stopped OK");
	ShutdownRequests(&state);
	puts("QR repaint OK");
}
