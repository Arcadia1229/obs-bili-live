#include "bili_api.h"
#include "qrcodegen.h"
#include "qt6_bridge.h"

#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdbool.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <mutex>
#include <deque>
#include <functional>
#include <vector>

// ============================================================================
// OBS Studio 33.0.3 Module + Frontend API dynamic loader
// ============================================================================

#define LIBOBS_API_VER ((33u << 24) | (0u << 16) | 3u)
#define OBS_EXPORT __declspec(dllexport)

typedef struct obs_module obs_module_t;
typedef struct obs_data obs_data_t;
typedef struct obs_service obs_service_t;
typedef void (*obs_frontend_cb)(void *private_data);
typedef void (*obs_frontend_event_cb)(int event, void *private_data);

enum { LOG_ERROR = 100, LOG_WARNING = 200, LOG_INFO = 300 };

// Verified from OBS Studio 33.0.3 frontend/api/obs-frontend-api.h
enum {
	OBS_FRONTEND_EVENT_STREAMING_STARTING = 0,
	OBS_FRONTEND_EVENT_STREAMING_STARTED = 1,
	OBS_FRONTEND_EVENT_STREAMING_STOPPING = 2,
	OBS_FRONTEND_EVENT_STREAMING_STOPPED = 3,
	OBS_FRONTEND_EVENT_EXIT = 17,
	OBS_FRONTEND_EVENT_FINISHED_LOADING = 26,
};

struct ObsApi {
	void (*blog)(int level, const char *fmt, ...) = nullptr;
	obs_data_t *(*obs_data_create)(void) = nullptr;
	void (*obs_data_release)(obs_data_t *data) = nullptr;
	void (*obs_data_set_string)(obs_data_t *data, const char *name, const char *val) = nullptr;
	obs_service_t *(*obs_service_create)(const char *id, const char *name, obs_data_t *settings, obs_data_t *hotkey_data) = nullptr;
	void (*obs_service_release)(obs_service_t *service) = nullptr;

	void *(*obs_frontend_add_tools_menu_item)(const char *name, obs_frontend_cb cb, void *private_data) = nullptr;
	void (*obs_frontend_add_event_callback)(obs_frontend_event_cb cb, void *private_data) = nullptr;
	void (*obs_frontend_remove_event_callback)(obs_frontend_event_cb cb, void *private_data) = nullptr;
	void *(*obs_frontend_get_main_window)(void) = nullptr;
	obs_data_t *(*obs_service_get_settings)(const obs_service_t *) = nullptr;
	const char *(*obs_data_get_string)(obs_data_t *, const char *) = nullptr;
	void (*obs_frontend_streaming_start)() = nullptr;
	void (*obs_frontend_streaming_stop)() = nullptr;
	bool (*obs_frontend_streaming_active)(void) = nullptr;
	obs_service_t *(*obs_frontend_get_streaming_service)(void) = nullptr;
	void (*obs_frontend_set_streaming_service)(obs_service_t *service) = nullptr;
	void (*obs_frontend_save_streaming_service)(void) = nullptr;

	bool Init() {
		HMODULE hObs = GetModuleHandleA("obs.dll");
		HMODULE hFe = GetModuleHandleA("obs-frontend-api.dll");
		if (!hObs || !hFe) return false;
		#define LOAD_OBS(fn) *(FARPROC *)&fn = GetProcAddress(hObs, #fn); if (!fn) return false
		#define LOAD_FE(fn)  *(FARPROC *)&fn = GetProcAddress(hFe, #fn);  if (!fn) return false
		LOAD_OBS(blog);
		LOAD_OBS(obs_data_create);
		LOAD_OBS(obs_data_release);
		LOAD_OBS(obs_data_set_string);
		LOAD_OBS(obs_service_create);
		LOAD_OBS(obs_service_release);
		LOAD_FE(obs_frontend_add_tools_menu_item);
		LOAD_FE(obs_frontend_add_event_callback);
		LOAD_FE(obs_frontend_remove_event_callback);
		LOAD_FE(obs_frontend_get_main_window);
		LOAD_OBS(obs_service_get_settings);
		LOAD_OBS(obs_data_get_string);
		LOAD_FE(obs_frontend_streaming_start);
		LOAD_FE(obs_frontend_streaming_stop);
		LOAD_FE(obs_frontend_streaming_active);
		LOAD_FE(obs_frontend_get_streaming_service);
		LOAD_FE(obs_frontend_set_streaming_service);
		LOAD_FE(obs_frontend_save_streaming_service);
		#undef LOAD_OBS
		#undef LOAD_FE
		return true;
	}
};

static ObsApi g_api;
static Qt6Bridge g_qt;
static obs_module_t *g_obs_module = nullptr;
static HINSTANCE g_hInst = nullptr;

// ============================================================================
// Helpers
// ============================================================================

static std::wstring Utf8ToW(const std::string &s) {
	if (s.empty()) return L"";
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	if (n <= 0) return L"";
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}

static void CopyTextToClipboard(HWND hwnd, const std::string &text) {
	std::wstring w = Utf8ToW(text);
	if (!OpenClipboard(hwnd)) return;
	EmptyClipboard();
	size_t bytes = (w.size() + 1) * sizeof(wchar_t);
	HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
	if (hMem) {
		void *dst = GlobalLock(hMem);
		if (dst) {
			memcpy(dst, w.c_str(), bytes);
			GlobalUnlock(hMem);
			SetClipboardData(CF_UNICODETEXT, hMem);
		}
	}
	CloseClipboard();
}

static bool MatchesService(const std::string &server, const std::string &key) {
	if (server.empty() || key.empty()) return false;
	auto *svc = g_api.obs_frontend_get_streaming_service();
	if (!svc) return false;
	auto *data = g_api.obs_service_get_settings(svc);
	if (!data) return false;
	const char *address = g_api.obs_data_get_string(data, "server");
	const char *code = g_api.obs_data_get_string(data, "key");
	bool matches = address && code && server == address && key == code;
	g_api.obs_data_release(data);
	return matches;
}

static bool ApplyObsRtmpSettingsOnly(const std::string &server, const std::string &key) {
	if (server.empty() || key.empty() || g_api.obs_frontend_streaming_active()) return false;
	obs_data_t *settings = g_api.obs_data_create();
	if (!settings) return false;
	g_api.obs_data_set_string(settings, "server", server.c_str());
	g_api.obs_data_set_string(settings, "key", key.c_str());

	obs_service_t *svc = g_api.obs_service_create("rtmp_custom", "Bilibili Live", settings, nullptr);
	g_api.obs_data_release(settings);

	if (!svc) return false;
	g_api.obs_frontend_set_streaming_service(svc);
	bool applied = g_api.obs_frontend_get_streaming_service() == svc && MatchesService(server, key);
	if (applied) g_api.obs_frontend_save_streaming_service();
	g_api.obs_service_release(svc);
	return applied;
}

// ============================================================================
// Native OBS Qt6 Dialog + Controls Dock Button State
// ============================================================================

enum CustomMsg {
	WM_BILI_QR_READY = WM_APP + 10,
	WM_BILI_QR_POLL_DONE,
	WM_BILI_ROOM_INFO_DONE,
	WM_BILI_TITLE_DONE,
	WM_BILI_AREA_LIST_DONE,
	WM_BILI_AREA_UPDATE_DONE,
	WM_BILI_START_DONE,
	WM_BILI_STOP_DONE,
};

enum class UiMode {
	LoginQr,
	Settings,
	FaceAuthQr,
};

class RequestQueue {
	std::mutex mutex;
	std::deque<std::function<void()>> pending;
	bool scheduled = false;

	// A single drain callback preserves FIFO order without reserving an idle thread.
	static void CALLBACK Drain(PTP_CALLBACK_INSTANCE, void *context, PTP_WORK) {
		auto &queue = *static_cast<RequestQueue *>(context);
		std::unique_lock<std::mutex> lock(queue.mutex);
		while (!queue.pending.empty()) {
			auto task = std::move(queue.pending.front());
			queue.pending.pop_front();
			lock.unlock();
			task();
			lock.lock();
		}
		queue.scheduled = false;
	}

	PTP_WORK work = CreateThreadpoolWork(Drain, this, nullptr);

public:
	bool Ready() const { return work != nullptr; }

	void Submit(std::function<void()> task) {
		std::lock_guard<std::mutex> lock(mutex);
		if (!work) return;
		pending.push_back(std::move(task));
		if (!scheduled) {
			scheduled = true;
			SubmitThreadpoolWork(work);
		}
	}

	void CancelPending() {
		std::lock_guard<std::mutex> lock(mutex);
		pending.clear();
	}

	void Stop() {
		PTP_WORK handle;
		{
			std::lock_guard<std::mutex> lock(mutex);
			handle = work;
			work = nullptr;
			pending.clear();
		}
		if (handle) {
			WaitForThreadpoolWorkCallbacks(handle, TRUE);
			CloseThreadpoolWork(handle);
		}
	}

	~RequestQueue() { Stop(); }
};

enum class Intent { None, Start, Stop, LinkedStop };

struct BiliState {
	RequestQueue tasks;
	WPARAM generation = 1;
	bool qrLoading = false;
	bool polling = false;
	bool fetching = false;
	// Invisible message-only HWND on Qt main thread for thread-safe async dispatch & QR timer
	HWND msgHwnd = nullptr;

	// Injected Qt6 QPushButtons inside OBS "控制按钮" (Controls Dock)
	void *dockBtn = nullptr;
	void *dockSettingsBtn = nullptr;

	// Native OBS-styled Qt6 QDialog & child widgets
	void *dialog = nullptr;
	void *rootLayout = nullptr;
	void *qrContainer = nullptr;
	void *settingsContainer = nullptr;

	// QR view widgets
	void *lblQrTitle = nullptr;
	void *lblQrImage = nullptr;
	void *btnRefreshQr = nullptr;
	void *btnFaceRetry = nullptr;
	void *btnFaceCancel = nullptr;

	// Settings view widgets
	void *lblRoomInfo = nullptr;
	void *btnRefreshInfo = nullptr;
	void *btnLogout = nullptr;
	void *editTitle = nullptr;
	void *btnSaveTitle = nullptr;
	void *editArea = nullptr;
	void *btnChangeArea = nullptr;
	void *editServer = nullptr;
	void *btnCopyServer = nullptr;
	void *editKey = nullptr;
	void *btnToggleKey = nullptr;
	void *btnCopyKey = nullptr;
	void *linkStream = nullptr;
	bool backgroundFetch = false;
	bool syncFailed = false;
	bool startRequested = false;
	bool streamMatched = false;
	bool stopping = false;
	bool pendingStop = false;
	bool startWithObs = false;

	// Area Picker Dialog (native OBS Qt6 QDialog)
	void *areaDialog = nullptr;
	void *lblAreaCurrent = nullptr;
	void *comboParentArea = nullptr;
	void *editAreaSearch = nullptr;
	void *listSubArea = nullptr;
	void *btnAreaOk = nullptr;
	void *btnAreaCancel = nullptr;

	std::vector<BiliParentArea> areaParents;
	// Non-owning rows into areaParents, cleared before replacing that cache.
	std::vector<const BiliSubArea *> displayedSubAreas;
	BiliSubArea pendingArea;
	bool areaListLoaded = false;
	bool areaListLoading = false;

	// Bottom bar
	void *lblStatus = nullptr;
	void *btnClose = nullptr;

	// Runtime state
	UiMode mode = UiMode::LoginQr;
	bool busy = false;
	bool keyVisible = false;
	Intent intent = Intent::None;
	bool refetch = false;
	bool expired = false;
	bool linkedStopRequest = false;
	unsigned failures = 0;
	unsigned qrFailures = 0;
	const char *busyText = "";
	bool hasQrImage = false;

	BiliCredentials creds;
	BiliRoomInfo room;
	std::string currentQrKey;
	std::string rtmpAddr;
	std::string rtmpCode;
};

static BiliState *g_st = nullptr;
static constexpr UINT_PTR TIMER_QR_POLL = 1;
static constexpr UINT_PTR TIMER_SYNC = 2;
static constexpr UINT_PTR TIMER_START = 3;
static constexpr UINT_PTR TIMER_STOP = 4;
static constexpr UINT_PTR TIMER_MASK = 5;

static UINT SyncDelay(bool visible, bool live, unsigned failures) {
	UINT delay = visible ? 15000 : live ? 30000 : 120000;
	while (failures && delay < 300000) {
		delay = (std::min)(delay * 2, 300000u);
		--failures;
	}
	return delay;
}

static void ScheduleSync(BiliState *st) {
	if (!st->msgHwnd || !st->creds.IsValid()) return;
	bool visible = st->dialog && g_qt.QWidget_isVisible(st->dialog);
	SetTimer(st->msgHwnd, TIMER_SYNC, SyncDelay(visible, st->room.live_status == 1, st->failures), nullptr);
}

static void MaskKey(BiliState *st) {
	if (st->msgHwnd) KillTimer(st->msgHwnd, TIMER_MASK);
	st->keyVisible = false;
	if (st->editKey) g_qt.QLineEdit_setEchoMode(st->editKey, QT_ECHO_PASSWORD);
	if (st->btnToggleKey) g_qt.SetButtonText(st->btnToggleKey, "显示");
}

static void ShowSettingsDialog(bool refreshInfo);
static void StartLoginQrAsync(BiliState *st);
static void FetchRoomInfoAsync(BiliState *st, bool background = false);
static void StartLiveAsync(BiliState *st);
static void StopLiveAsync(BiliState *st);

static void SyncDockButton(BiliState *st) {
	if (!st || !st->dockBtn || !g_qt.loaded) return;

	if (st->startRequested || st->pendingStop || st->stopping || st->intent != Intent::None) {
		g_qt.QWidget_setEnabled(st->dockBtn, false);
		g_qt.SetButtonText(st->dockBtn, st->startRequested ? "正在启动 OBS 推流..." :
			(st->intent != Intent::None ? "正在确认直播状态..." : "正在停止直播..."));
		return;
	}
	if (st->busy) {
		g_qt.QWidget_setEnabled(st->dockBtn, false);
		g_qt.SetButtonText(st->dockBtn, st->busyText);
		return;
	}

	g_qt.QWidget_setEnabled(st->dockBtn, true);
	bool isLive = (st->creds.IsValid() && st->room.ok && st->room.live_status == 1);
	g_qt.SetButtonText(st->dockBtn, st->expired ? "登录失效，请重新扫码" : isLive ? "停止B站直播" : "开始B站直播");
	g_qt.QAbstractButton_setChecked(st->dockBtn, isLive);
}

static void SetStatus(BiliState *st, const std::string &msg) {
	if (st && st->lblStatus && g_qt.loaded) {
		g_qt.SetLabelText(st->lblStatus, msg.c_str());
	}
}

static void RenderQrToLabel(BiliState *st, const std::string &text) {
	st->hasQrImage = false;
	if (!st->lblQrImage || text.empty() || !g_qt.loaded) return;

	uint8_t tempBuf[qrcodegen_BUFFER_LEN_MAX];
	uint8_t qrBuf[qrcodegen_BUFFER_LEN_MAX];
	if (!qrcodegen_encodeText(text.c_str(), tempBuf, qrBuf, qrcodegen_Ecc_LOW,
	                          qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true)) {
		return;
	}

	int qrSize = qrcodegen_getSize(qrBuf);
	const int imgSize = 220;
	const int quiet = 4;
	int totalModules = qrSize + quiet * 2;
	int modPx = imgSize / totalModules;
	if (modPx < 1) modPx = 1;
	int drawSize = modPx * qrSize;
	int offset = (imgSize - drawSize) / 2;

	st->hasQrImage = g_qt.SetLabelRgb32Image(st->lblQrImage, imgSize, imgSize, [&](uint32_t *pixels) {
		std::fill_n(pixels, imgSize * imgSize, 0xFFFFFFFFu);
		for (int y = 0; y < qrSize; ++y) {
			for (int x = 0; x < qrSize; ++x) {
				if (!qrcodegen_getModule(qrBuf, x, y)) continue;
				auto *row = pixels + (offset + y * modPx) * imgSize + offset + x * modPx;
				for (int dy = 0; dy < modPx; ++dy)
					std::fill_n(row + dy * imgSize, modPx, 0xFF141414u);
			}
		}
	});
}

static void SyncOptions(BiliState *st) {
	if (st->linkStream) g_qt.QAbstractButton_setChecked(st->linkStream, st->creds.linked);
}

static void on_link_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	auto next = st->creds;
	next.linked = g_qt.QAbstractButton_isChecked(st->linkStream);
	if (!BiliApi::SaveCredentials(next)) {
		SyncOptions(st);
		SetStatus(st, "联动设置保存失败，请检查配置文件权限");
		return;
	}
	st->creds = next;
	SetStatus(st, "联动设置已保存");
}

static void UpdateViewMode(BiliState *st) {
	if (!st || !st->dialog || !g_qt.loaded) return;
	bool isLogin = (st->mode == UiMode::LoginQr);
	bool isFace  = (st->mode == UiMode::FaceAuthQr);
	bool isSet   = (st->mode == UiMode::Settings);
	if (isSet) {
		SyncOptions(st);
		// QLabel otherwise retains its last pixmap throughout the live stream.
		g_qt.SetLabelText(st->lblQrImage, "");
		st->hasQrImage = false;
	}

	g_qt.QWidget_setVisible(st->qrContainer, isLogin || isFace);
	g_qt.QWidget_setVisible(st->settingsContainer, isSet);

	g_qt.QWidget_setVisible(st->btnRefreshQr, isLogin);
	g_qt.QWidget_setVisible(st->btnFaceRetry, isFace);
	g_qt.QWidget_setVisible(st->btnFaceCancel, isFace);

	if (isLogin) {
		g_qt.SetLabelText(st->lblQrTitle, "请使用手机 B 站 APP 扫码登录");
	} else if (isFace) {
		g_qt.SetLabelText(st->lblQrTitle, "请使用手机 B 站 APP 扫码完成人脸识别");
	}

	// Each page has a fixed client size. Only a mode change may resize it.
	g_qt.QWidget_setFixedSize(st->dialog, isSet ? 520 : 380, isSet ? 450 : 400);
	g_qt.QLayout_activate(st->rootLayout);
}

static std::string FormatAreaDisplay(const BiliRoomInfo &room) {
	if (!room.ok) return "";
	std::string area = room.area_v2_parent_name;
	if (!room.area_v2_name.empty()) {
		if (!area.empty()) area += " · ";
		area += room.area_v2_name;
	}
	return area.empty() ? "未设置" : area;
}

static void UpdateRoomInfoUI(BiliState *st, bool replaceTitle = false) {
	if (!st || !g_qt.loaded) return;
	if (st->lblRoomInfo) {
		if (!st->room.ok) {
			g_qt.SetLabelText(st->lblRoomInfo, ("直播间信息: " + st->room.error).c_str());
		} else {
			const char *liveStr = (st->room.live_status == 1) ? "直播中" : "未开播";
			char buf[256];
			snprintf(buf, sizeof(buf), "房间 %lld · B站%s · OBS%s",
				(long long)st->room.room_id, liveStr,
				g_api.obs_frontend_streaming_active() ? "推流中" : "未推流");
			g_qt.SetLabelText(st->lblRoomInfo, buf);
			if (replaceTitle && st->editTitle) {
				g_qt.SetLineEditText(st->editTitle, st->room.title.c_str());
			}
			std::string areaStr = FormatAreaDisplay(st->room);
			if (st->editArea) {
				g_qt.SetLineEditText(st->editArea, areaStr.c_str());
			}
			if (st->lblAreaCurrent) {
				g_qt.SetLabelText(st->lblAreaCurrent, ("当前分区：" + areaStr).c_str());
			}
		}
	}
	SyncDockButton(st);
}

// ============================================================================
// Async operations (worker threads -> PostMessageW -> msgHwnd on Qt GUI thread)
// ============================================================================

static void ResetRequests(BiliState *st) {
	if (st->msgHwnd) KillTimer(st->msgHwnd, TIMER_QR_POLL);
	++st->generation;
	st->tasks.CancelPending();
	st->qrLoading = st->polling = st->fetching = false;
	st->areaListLoading = st->refetch = false;
	st->intent = Intent::None;
	st->failures = st->qrFailures = 0;
	st->syncFailed = false;
	st->currentQrKey.clear();
	st->hasQrImage = false;
}

static void EndQrPolling(BiliState *st) {
	ResetRequests(st);
	g_qt.SetLabelText(st->lblQrImage, "");
	// Close only on the same serialized queue as the WinHTTP requests.
	st->tasks.Submit(BiliApi::CloseSession);
}

static void StartLoginQrAsync(BiliState *st) {
	if (st->qrLoading || st->creds.IsValid()) return;
	ResetRequests(st);
	st->qrLoading = true;
	st->mode = UiMode::LoginQr;
	g_qt.SetLabelText(st->lblQrImage, "二维码加载中...");
	UpdateViewMode(st);
	SetStatus(st, "正在获取 B 站登录二维码...");

	HWND hwnd = st->msgHwnd;
	st->tasks.Submit([generation = st->generation, hwnd]() {
		auto *res = new BiliQrLoginSession(BiliApi::GenerateLoginQr());
		if (!PostMessageW(hwnd, WM_BILI_QR_READY, generation, (LPARAM)res)) delete res;
	});
}

static void FetchRoomInfoAsync(BiliState *st, bool background) {
	if (!st->creds.IsValid() || st->fetching || st->busy || st->startRequested ||
	    st->pendingStop || st->stopping) return;
	st->fetching = true;
	st->backgroundFetch = background;
	if (!background) SetStatus(st, "正在获取直播间信息...");
	HWND hwnd = st->msgHwnd;
	BiliCredentials creds = st->creds;
	st->tasks.Submit([generation = st->generation, hwnd, creds]() {
		auto *res = new BiliRoomInfo(BiliApi::GetRoomInfo(creds));
		if (!PostMessageW(hwnd, WM_BILI_ROOM_INFO_DONE, generation, (LPARAM)res)) delete res;
	});
}

static void StartLiveAsync(BiliState *st) {
	if (st->busy || st->startRequested || st->pendingStop || st->stopping) return;
	if (!st->creds.IsValid()) {
		ShowSettingsDialog(false);
		return;
	}
	if (g_api.obs_frontend_streaming_active()) {
		SyncDockButton(st);
		MessageBoxW(nullptr, L"OBS 正在推流，请停止推流后再开启 B 站直播。", L"B站直播", MB_ICONWARNING);
		return;
	}
	st->busyText = "正在开启B站直播...";
	st->busy = true;
	SyncDockButton(st);
	st->startWithObs = st->creds.linked;
	SetStatus(st, "正在开启 B 站直播...");

	HWND hwnd = st->msgHwnd;
	BiliCredentials creds = st->creds;
	int64_t roomId = st->room.room_id;
	int64_t areaId = st->room.area_v2_id;
	st->tasks.Submit([generation = st->generation, hwnd, creds, roomId, areaId]() {
		auto *res = new BiliStartLiveResult(BiliApi::StartLive(creds, roomId, areaId));
		if (!PostMessageW(hwnd, WM_BILI_START_DONE, generation, (LPARAM)res)) delete res;
	});
}

static void StopLiveAsync(BiliState *st) {
	if (st->busy || !st->room.ok || st->room.room_id <= 0) return;

	st->busyText = "正在停止B站直播...";
	st->busy = true;
	SyncDockButton(st);
	SetStatus(st, "正在停止 B 站直播...");

	HWND hwnd = st->msgHwnd;
	BiliCredentials creds = st->creds;
	int64_t roomId = st->room.room_id;
	st->tasks.Submit([generation = st->generation, hwnd, creds, roomId]() {
		auto *res = new BiliSimpleResult(BiliApi::StopLive(creds, roomId));
		if (!PostMessageW(hwnd, WM_BILI_STOP_DONE, generation, (LPARAM)res)) delete res;
	});
}

static void SaveTitleAsync(BiliState *st) {
	if (st->busy || st->intent != Intent::None || st->pendingStop || st->stopping || !st->room.ok || !st->editTitle) return;
	std::string newTitle = g_qt.GetLineEditText(st->editTitle);
	if (newTitle.empty()) {
		SetStatus(st, "直播间标题不能为空");
		return;
	}
	st->busyText = "正在保存标题...";
	st->busy = true;
	SyncDockButton(st);
	if (st->btnSaveTitle) g_qt.QWidget_setEnabled(st->btnSaveTitle, false);
	SetStatus(st, "正在保存直播间标题...");

	HWND hwnd = st->msgHwnd;
	BiliCredentials creds = st->creds;
	int64_t roomId = st->room.room_id;
	st->tasks.Submit([generation = st->generation, hwnd, creds, roomId, newTitle]() {
		auto *res = new BiliSimpleResult(BiliApi::UpdateRoomTitle(creds, roomId, newTitle));
		if (!PostMessageW(hwnd, WM_BILI_TITLE_DONE, generation, (LPARAM)res)) delete res;
	});
}

// ============================================================================
// Qt Button Click Callbacks
// ============================================================================

static void CheckLiveState(BiliState *st, Intent intent) {
	if (st->intent != Intent::None || st->busy || st->pendingStop || st->stopping ||
	    st->startRequested || !st->creds.IsValid()) return;
	st->intent = intent;
	// A background request sent before the click cannot authorize this operation.
	st->refetch = st->fetching;
	SyncDockButton(st);
	if (!st->refetch) FetchRoomInfoAsync(st);
}

static void on_dock_btn_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (!st || st->busy || st->startRequested || st->pendingStop || st->stopping) return;
	if (!st->creds.IsValid()) {
		SyncDockButton(st);
		ShowSettingsDialog(false);
		return;
	}
	CheckLiveState(st, st->room.ok && st->room.live_status == 1 ? Intent::Stop : Intent::Start);
}

static void on_refresh_qr_clicked(void *ud) { StartLoginQrAsync(static_cast<BiliState *>(ud)); }

static void on_face_retry_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	st->mode = UiMode::Settings;
	UpdateViewMode(st);
	g_qt.QWidget_hide(st->dialog);
	CheckLiveState(st, Intent::Start);
}

static void on_face_cancel_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	st->mode = UiMode::Settings;
	UpdateViewMode(st);
	SetStatus(st, "已取消人脸识别");
}

static void on_refresh_info_clicked(void *ud) { FetchRoomInfoAsync(static_cast<BiliState *>(ud)); }

static void ClearStream(BiliState *st);

static void ResetAccount(BiliState *st, bool expired) {
	ResetRequests(st);
	st->expired = expired;
	if (st->areaDialog) g_qt.QWidget_hide(st->areaDialog);
	if (st->msgHwnd) {
		KillTimer(st->msgHwnd, TIMER_SYNC);
		KillTimer(st->msgHwnd, TIMER_START);
		KillTimer(st->msgHwnd, TIMER_STOP);
	}
	st->creds = {};
	st->room = {};
	st->mode = UiMode::LoginQr;
	st->busy = st->streamMatched = st->stopping = st->startRequested = st->pendingStop = false;
	st->linkedStopRequest = false;
	ClearStream(st);
	if (st->editTitle) g_qt.SetLineEditText(st->editTitle, "");
	if (st->editArea) g_qt.SetLineEditText(st->editArea, "");
	if (st->btnSaveTitle) g_qt.QWidget_setEnabled(st->btnSaveTitle, true);
	if (st->btnChangeArea) g_qt.QWidget_setEnabled(st->btnChangeArea, true);
	SyncDockButton(st);
	if (st->dialog) {
		UpdateViewMode(st);
		if (g_qt.QWidget_isVisible(st->dialog)) StartLoginQrAsync(st);
		if (expired) SetStatus(st, "登录已失效，请重新扫码");
	}
}

static bool HandleExpired(BiliState *st, int code) {
	if (code != -101) return false;
	bool removed = BiliApi::ClearCredentials();
	ResetAccount(st, true);
	if (!removed) SetStatus(st, "登录已失效，清除旧凭证失败，请检查权限");
	return true;
}

static void on_logout_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (st->busy || st->startRequested || st->pendingStop || st->stopping) {
		SetStatus(st, "请等待当前操作完成后再退出登录");
		return;
	}
	if (!BiliApi::ClearCredentials()) {
		SetStatus(st, "无法删除登录凭证，请检查配置文件权限");
		return;
	}
	ResetAccount(st, false);
}

static void on_save_title_clicked(void *ud) { SaveTitleAsync(static_cast<BiliState *>(ud)); }

static std::string ToLowerAscii(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

static void RefreshAreaSubList(BiliState *st) {
	if (!st || !st->listSubArea || !g_qt.loaded) return;
	g_qt.QListWidget_clear(st->listSubArea);
	st->displayedSubAreas.clear();

	std::string query = st->editAreaSearch ? ToLowerAscii(g_qt.GetLineEditText(st->editAreaSearch)) : "";
	int selectedRow = -1;

	if (!query.empty()) {
		// Search across ALL parent categories
		for (const auto &p : st->areaParents) {
			for (const auto &c : p.children) {
				std::string combined = p.name + " · " + c.name;
				if (ToLowerAscii(combined).find(query) != std::string::npos) {
					int row = (int)st->displayedSubAreas.size();
					st->displayedSubAreas.push_back(&c);
					g_qt.ListWidgetInsertItem(st->listSubArea, row, combined.c_str());
					if (c.id == st->room.area_v2_id) selectedRow = row;
				}
			}
		}
	} else {
		int pIdx = st->comboParentArea ? g_qt.QComboBox_currentIndex(st->comboParentArea) : 0;
		if (pIdx >= 0 && pIdx < (int)st->areaParents.size()) {
			const auto &p = st->areaParents[pIdx];
			for (const auto &c : p.children) {
				int row = (int)st->displayedSubAreas.size();
				st->displayedSubAreas.push_back(&c);
				g_qt.ListWidgetInsertItem(st->listSubArea, row, c.name.c_str());
				if (c.id == st->room.area_v2_id) selectedRow = row;
			}
		}
	}

	if (selectedRow >= 0) {
		g_qt.QListWidget_setCurrentRow(st->listSubArea, selectedRow);
	} else if (!st->displayedSubAreas.empty()) {
		g_qt.QListWidget_setCurrentRow(st->listSubArea, 0);
	}
}

static void PopulateAreaPickerDialog(BiliState *st) {
	if (!st || !st->comboParentArea || !g_qt.loaded) return;
	g_qt.QComboBox_clear(st->comboParentArea);

	int currentParentIdx = 0;
	for (int i = 0; i < (int)st->areaParents.size(); ++i) {
		g_qt.ComboBoxInsertItem(st->comboParentArea, i, st->areaParents[i].name.c_str());
		for (const auto &c : st->areaParents[i].children) {
			if (c.id == st->room.area_v2_id) {
				currentParentIdx = i;
				break;
			}
		}
	}
	if (!st->areaParents.empty()) {
		g_qt.QComboBox_setCurrentIndex(st->comboParentArea, currentParentIdx);
	}
	if (st->editAreaSearch) g_qt.SetLineEditText(st->editAreaSearch, "");
	RefreshAreaSubList(st);
}

static void on_area_parent_changed(void *ud) {
	RefreshAreaSubList(static_cast<BiliState *>(ud));
}

static void on_area_search_changed(void *ud) {
	RefreshAreaSubList(static_cast<BiliState *>(ud));
}

static void ConfirmSelectedArea(BiliState *st) {
	if (!st || st->busy || st->intent != Intent::None || st->pendingStop || st->stopping || !st->room.ok || !st->listSubArea) return;
	int row = g_qt.QListWidget_currentRow(st->listSubArea);
	if (row < 0 || row >= (int)st->displayedSubAreas.size()) {
		SetStatus(st, "请先选择一个直播分区");
		return;
	}

	st->pendingArea = *st->displayedSubAreas[row];
	if (st->areaDialog) g_qt.QWidget_hide(st->areaDialog);

	st->busyText = "正在切换分区...";
	st->busy = true;
	SyncDockButton(st);
	if (st->btnChangeArea) g_qt.QWidget_setEnabled(st->btnChangeArea, false);
	SetStatus(st, "正在切换直播分区为 " + st->pendingArea.parent_name + " · " + st->pendingArea.name + " ...");

	HWND hwnd = st->msgHwnd;
	BiliCredentials creds = st->creds;
	int64_t roomId = st->room.room_id;
	int64_t areaId = st->pendingArea.id;
	st->tasks.Submit([generation = st->generation, hwnd, creds, roomId, areaId]() {
		auto *res = new BiliSimpleResult(BiliApi::UpdateRoomArea(creds, roomId, areaId));
		if (!PostMessageW(hwnd, WM_BILI_AREA_UPDATE_DONE, generation, (LPARAM)res)) delete res;
	});
}

static void on_area_ok_clicked(void *ud) { ConfirmSelectedArea(static_cast<BiliState *>(ud)); }
static void on_area_item_dblclicked(void *ud) { ConfirmSelectedArea(static_cast<BiliState *>(ud)); }
static void on_area_cancel_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (st && st->areaDialog) g_qt.QWidget_hide(st->areaDialog);
}

static void EnsureAreaDialogCreated(BiliState *st) {
	if (!st || st->areaDialog || !g_qt.loaded) return;

	void *dlg = g_qt.CreateQDialog(st->dialog);
	if (!dlg) return;
	g_qt.SetWindowTitle(dlg, "选择直播分区");
	g_qt.QWidget_resize(dlg, 460, 440);
	g_qt.QWidget_setMinimumWidth(dlg, 420);

	void *lay = g_qt.CreateVBoxLayout(dlg);
	g_qt.QLayout_setContentsMargins(lay, 14, 14, 14, 14);
	g_qt.QBoxLayout_setSpacing(lay, 10);

	st->lblAreaCurrent = g_qt.CreateLabel(("当前分区：" + FormatAreaDisplay(st->room)).c_str(), dlg);
	g_qt.SetStyleSheet(st->lblAreaCurrent, "font-weight: bold;");
	g_qt.QBoxLayout_addWidget(lay, st->lblAreaCurrent, 0, 0);

	void *filterRow = g_qt.CreateHBoxLayout(nullptr);
	st->comboParentArea = g_qt.CreateComboBox(dlg);
	g_qt.QWidget_setMinimumWidth(st->comboParentArea, 130);
	g_qt.ConnectSignal(st->comboParentArea, g_qt.sym_comboMetaObject, "currentIndexChanged(int)", on_area_parent_changed, st);
	g_qt.QBoxLayout_addWidget(filterRow, st->comboParentArea, 0, 0);

	st->editAreaSearch = g_qt.CreateLineEdit(dlg);
	g_qt.SetLineEditPlaceholder(st->editAreaSearch, "输入关键词快速搜索全部分区...");
	g_qt.ConnectSignal(st->editAreaSearch, g_qt.sym_lineEditMetaObject, "textChanged(QString)", on_area_search_changed, st);
	g_qt.QBoxLayout_addWidget(filterRow, st->editAreaSearch, 1, 0);
	g_qt.QBoxLayout_addLayout(lay, filterRow, 0);

	st->listSubArea = g_qt.CreateListWidget(dlg);
	g_qt.ConnectSignal(st->listSubArea, g_qt.sym_listWidgetMetaObject, "itemDoubleClicked(QListWidgetItem*)", on_area_item_dblclicked, st);
	g_qt.QBoxLayout_addWidget(lay, st->listSubArea, 1, 0);

	void *btnRow = g_qt.CreateHBoxLayout(nullptr);
	g_qt.QBoxLayout_addStretch(btnRow, 1);

	st->btnAreaOk = g_qt.CreatePushButton("确定", dlg);
	g_qt.QWidget_setMinimumWidth(st->btnAreaOk, 84);
	g_qt.ConnectButtonClicked(st->btnAreaOk, on_area_ok_clicked, st);
	g_qt.QBoxLayout_addWidget(btnRow, st->btnAreaOk, 0, 0);

	st->btnAreaCancel = g_qt.CreatePushButton("取消", dlg);
	g_qt.QWidget_setMinimumWidth(st->btnAreaCancel, 84);
	g_qt.ConnectButtonClicked(st->btnAreaCancel, on_area_cancel_clicked, st);
	g_qt.QBoxLayout_addWidget(btnRow, st->btnAreaCancel, 0, 0);
	g_qt.QBoxLayout_addLayout(lay, btnRow, 0);

	st->areaDialog = dlg;
}

static void on_change_area_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (!st || !st->room.ok) {
		SetStatus(st, "请先刷新获取直播间信息");
		return;
	}
	EnsureAreaDialogCreated(st);
	if (!st->areaDialog) return;

	g_qt.SetLabelText(st->lblAreaCurrent, ("当前分区：" + FormatAreaDisplay(st->room)).c_str());
	g_qt.QWidget_show(st->areaDialog);
	g_qt.QWidget_raise(st->areaDialog);
	g_qt.QWidget_activateWindow(st->areaDialog);

	if (st->areaListLoaded) {
		PopulateAreaPickerDialog(st);
	} else if (!st->areaListLoading) {
		st->areaListLoading = true;
		g_qt.QListWidget_clear(st->listSubArea);
		g_qt.ListWidgetInsertItem(st->listSubArea, 0, "正在加载 B 站分区列表...");
		HWND hwnd = st->msgHwnd;
		st->tasks.Submit([generation = st->generation, hwnd]() {
			auto *res = new BiliAreaListResult(BiliApi::GetAreaList());
			if (!PostMessageW(hwnd, WM_BILI_AREA_LIST_DONE, generation, (LPARAM)res)) delete res;
		});
	}
}

static void on_copy_server_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (!st->rtmpAddr.empty()) {
		CopyTextToClipboard(st->msgHwnd, st->rtmpAddr);
		SetStatus(st, "已复制推流服务器地址到剪贴板");
	}
}

static void on_copy_key_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (!st->rtmpCode.empty()) {
		CopyTextToClipboard(st->msgHwnd, st->rtmpCode);
		SetStatus(st, "已复制推流码到剪贴板（注意防泄露）");
	}
}

static void on_toggle_key_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	if (st->keyVisible) {
		MaskKey(st);
		return;
	}
	if (st->rtmpCode.empty() || !st->msgHwnd || !SetTimer(st->msgHwnd, TIMER_MASK, 10000, nullptr)) return;
	st->keyVisible = true;
	g_qt.QLineEdit_setEchoMode(st->editKey, QT_ECHO_NORMAL);
	g_qt.SetButtonText(st->btnToggleKey, "隐藏");
}

static void on_close_clicked(void *ud) {
	auto *st = static_cast<BiliState *>(ud);
	MaskKey(st);
	if (st->mode == UiMode::LoginQr) EndQrPolling(st);
	if (st->dialog) g_qt.QWidget_hide(st->dialog);
	ScheduleSync(st);
}

// ============================================================================
// Build Native OBS-styled Qt6 QDialog
// ============================================================================

static void EnsureQtDialogCreated(BiliState *st) {
	if (!st || st->dialog || !g_qt.Init()) return;

	void *mainWin = g_api.obs_frontend_get_main_window();
	void *dlg = g_qt.CreateQDialog(mainWin);
	if (!dlg) return;

	g_qt.SetWindowTitle(dlg, "B站直播设置");

	void *rootLay = g_qt.CreateVBoxLayout(dlg);
	st->rootLayout = rootLay;
	g_qt.QLayout_setContentsMargins(rootLay, 16, 16, 16, 14);
	g_qt.QBoxLayout_setSpacing(rootLay, 12);

	// ------------------------------------------------------------------------
	// 1. QR View Container (Login QR + Face Auth QR)
	// ------------------------------------------------------------------------
	st->qrContainer = g_qt.CreateWidget(dlg);
	void *qrLay = g_qt.CreateVBoxLayout(st->qrContainer);
	g_qt.QLayout_setContentsMargins(qrLay, 0, 0, 0, 0);
	g_qt.QBoxLayout_setSpacing(qrLay, 10);

	st->lblQrTitle = g_qt.CreateLabel("请使用手机 B 站 APP 扫码登录", st->qrContainer);
	g_qt.QLabel_setAlignment(st->lblQrTitle, QT_ALIGN_CENTER);
	g_qt.QLabel_setWordWrap(st->lblQrTitle, true);
	g_qt.SetStyleSheet(st->lblQrTitle, "font-size: 14px; font-weight: bold;");
	g_qt.QBoxLayout_addWidget(qrLay, st->lblQrTitle, 0, 0);

	st->lblQrImage = g_qt.CreateLabel("二维码加载中...", st->qrContainer);
	g_qt.QWidget_setFixedSize(st->lblQrImage, 232, 232);
	g_qt.QLabel_setAlignment(st->lblQrImage, QT_ALIGN_CENTER);
	g_qt.SetStyleSheet(st->lblQrImage, "background: #ffffff; border-radius: 8px; padding: 6px; color: #333333;");
	g_qt.QBoxLayout_addWidget(qrLay, st->lblQrImage, 0, QT_ALIGN_HCENTER);

	void *qrBtnRow = g_qt.CreateHBoxLayout(nullptr);
	g_qt.QBoxLayout_addStretch(qrBtnRow, 1);

	st->btnRefreshQr = g_qt.CreatePushButton("刷新二维码", st->qrContainer);
	g_qt.QWidget_setMinimumWidth(st->btnRefreshQr, 120);
	g_qt.ConnectButtonClicked(st->btnRefreshQr, on_refresh_qr_clicked, st);
	g_qt.QBoxLayout_addWidget(qrBtnRow, st->btnRefreshQr, 0, 0);

	st->btnFaceRetry = g_qt.CreatePushButton("已完成认证，立即开播", st->qrContainer);
	g_qt.QWidget_setMinimumWidth(st->btnFaceRetry, 165);
	g_qt.ConnectButtonClicked(st->btnFaceRetry, on_face_retry_clicked, st);
	g_qt.QBoxLayout_addWidget(qrBtnRow, st->btnFaceRetry, 0, 0);

	st->btnFaceCancel = g_qt.CreatePushButton("返回", st->qrContainer);
	g_qt.QWidget_setMinimumWidth(st->btnFaceCancel, 80);
	g_qt.ConnectButtonClicked(st->btnFaceCancel, on_face_cancel_clicked, st);
	g_qt.QBoxLayout_addWidget(qrBtnRow, st->btnFaceCancel, 0, 0);

	g_qt.QBoxLayout_addStretch(qrBtnRow, 1);
	g_qt.QBoxLayout_addLayout(qrLay, qrBtnRow, 0);
	g_qt.QBoxLayout_addWidget(rootLay, st->qrContainer, 1, QT_ALIGN_VCENTER);

	// ------------------------------------------------------------------------
	// 2. Settings View Container (Native OBS QGroupBox cards)
	// ------------------------------------------------------------------------
	st->settingsContainer = g_qt.CreateWidget(dlg);
	void *setLay = g_qt.CreateVBoxLayout(st->settingsContainer);
	g_qt.QLayout_setContentsMargins(setLay, 0, 0, 0, 0);
	g_qt.QBoxLayout_setSpacing(setLay, 12);

	// Card 1: 直播间信息
	void *grpRoom = g_qt.CreateGroupBox("直播间信息", st->settingsContainer);
	void *grpRoomLay = g_qt.CreateVBoxLayout(grpRoom);
	g_qt.QLayout_setContentsMargins(grpRoomLay, 12, 10, 12, 10);
	g_qt.QBoxLayout_setSpacing(grpRoomLay, 8);

	void *roomTopRow = g_qt.CreateHBoxLayout(nullptr);
	st->lblRoomInfo = g_qt.CreateLabel("正在获取直播间信息...", grpRoom);
	g_qt.QLabel_setWordWrap(st->lblRoomInfo, true);
	g_qt.QBoxLayout_addWidget(roomTopRow, st->lblRoomInfo, 1, 0);

	st->btnRefreshInfo = g_qt.CreatePushButton("刷新", grpRoom);
	g_qt.ConnectButtonClicked(st->btnRefreshInfo, on_refresh_info_clicked, st);
	g_qt.QBoxLayout_addWidget(roomTopRow, st->btnRefreshInfo, 0, 0);

	st->btnLogout = g_qt.CreatePushButton("退出登录", grpRoom);
	g_qt.ConnectButtonClicked(st->btnLogout, on_logout_clicked, st);
	g_qt.QBoxLayout_addWidget(roomTopRow, st->btnLogout, 0, 0);
	g_qt.QBoxLayout_addLayout(grpRoomLay, roomTopRow, 0);

	void *titleRow = g_qt.CreateHBoxLayout(nullptr);
	void *lblTitle = g_qt.CreateLabel("直播标题：", grpRoom);
	g_qt.QBoxLayout_addWidget(titleRow, lblTitle, 0, 0);

	st->editTitle = g_qt.CreateLineEdit(grpRoom);
	g_qt.SetLineEditPlaceholder(st->editTitle, "输入直播间标题...");
	g_qt.QBoxLayout_addWidget(titleRow, st->editTitle, 1, 0);

	st->btnSaveTitle = g_qt.CreatePushButton("修改标题", grpRoom);
	g_qt.ConnectButtonClicked(st->btnSaveTitle, on_save_title_clicked, st);
	g_qt.QBoxLayout_addWidget(titleRow, st->btnSaveTitle, 0, 0);
	g_qt.QBoxLayout_addLayout(grpRoomLay, titleRow, 0);

	void *areaRow = g_qt.CreateHBoxLayout(nullptr);
	void *lblArea = g_qt.CreateLabel("直播分区：", grpRoom);
	g_qt.QBoxLayout_addWidget(areaRow, lblArea, 0, 0);

	st->editArea = g_qt.CreateLineEdit(grpRoom);
	g_qt.QLineEdit_setReadOnly(st->editArea, true);
	g_qt.SetLineEditPlaceholder(st->editArea, "未设置分区");
	g_qt.QBoxLayout_addWidget(areaRow, st->editArea, 1, 0);

	st->btnChangeArea = g_qt.CreatePushButton("修改分区", grpRoom);
	g_qt.ConnectButtonClicked(st->btnChangeArea, on_change_area_clicked, st);
	g_qt.QBoxLayout_addWidget(areaRow, st->btnChangeArea, 0, 0);
	g_qt.QBoxLayout_addLayout(grpRoomLay, areaRow, 0);

	g_qt.QBoxLayout_addWidget(setLay, grpRoom, 0, 0);

	// Card 2: 推流信息
	void *grpStream = g_qt.CreateGroupBox("推流信息", st->settingsContainer);
	void *grpStreamLay = g_qt.CreateVBoxLayout(grpStream);
	g_qt.QLayout_setContentsMargins(grpStreamLay, 12, 10, 12, 10);
	g_qt.QBoxLayout_setSpacing(grpStreamLay, 8);

	void *srvRow = g_qt.CreateHBoxLayout(nullptr);
	void *lblSrv = g_qt.CreateLabel("服务器：", grpStream);
	g_qt.QWidget_setMinimumWidth(lblSrv, 58);
	g_qt.QBoxLayout_addWidget(srvRow, lblSrv, 0, 0);

	st->editServer = g_qt.CreateLineEdit(grpStream);
	g_qt.QLineEdit_setReadOnly(st->editServer, true);
	g_qt.SetLineEditPlaceholder(st->editServer, "点击「开始B站直播」后自动获取");
	g_qt.QBoxLayout_addWidget(srvRow, st->editServer, 1, 0);

	st->btnCopyServer = g_qt.CreatePushButton("复制", grpStream);
	g_qt.ConnectButtonClicked(st->btnCopyServer, on_copy_server_clicked, st);
	g_qt.QBoxLayout_addWidget(srvRow, st->btnCopyServer, 0, 0);
	g_qt.QBoxLayout_addLayout(grpStreamLay, srvRow, 0);

	void *keyRow = g_qt.CreateHBoxLayout(nullptr);
	void *lblKey = g_qt.CreateLabel("推流码：", grpStream);
	g_qt.QWidget_setMinimumWidth(lblKey, 58);
	g_qt.QBoxLayout_addWidget(keyRow, lblKey, 0, 0);

	st->editKey = g_qt.CreateLineEdit(grpStream);
	g_qt.QLineEdit_setReadOnly(st->editKey, true);
	g_qt.QLineEdit_setEchoMode(st->editKey, QT_ECHO_PASSWORD);
	g_qt.SetLineEditPlaceholder(st->editKey, "默认隐藏以防直播泄露");
	g_qt.QBoxLayout_addWidget(keyRow, st->editKey, 1, 0);

	st->btnToggleKey = g_qt.CreatePushButton("显示", grpStream);
	g_qt.ConnectButtonClicked(st->btnToggleKey, on_toggle_key_clicked, st);
	g_qt.QBoxLayout_addWidget(keyRow, st->btnToggleKey, 0, 0);

	st->btnCopyKey = g_qt.CreatePushButton("复制", grpStream);
	g_qt.ConnectButtonClicked(st->btnCopyKey, on_copy_key_clicked, st);
	g_qt.QBoxLayout_addWidget(keyRow, st->btnCopyKey, 0, 0);
	g_qt.QBoxLayout_addLayout(grpStreamLay, keyRow, 0);

	st->linkStream = g_qt.CreateCheckBox("OBS 与 B 站开播、停播联动", grpStream);
	g_qt.ConnectButtonClicked(st->linkStream, on_link_clicked, st);
	g_qt.QBoxLayout_addWidget(grpStreamLay, st->linkStream, 0, 0);

	for (auto *widget : {st->editServer, st->editKey, st->btnCopyServer, st->btnCopyKey,
	                     st->btnToggleKey})
		g_qt.QWidget_setMinimumHeight(widget, 32);

	g_qt.QBoxLayout_addWidget(setLay, grpStream, 0, 0);
	g_qt.QBoxLayout_addStretch(setLay, 1);
	g_qt.QBoxLayout_addWidget(rootLay, st->settingsContainer, 1, 0);

	// ------------------------------------------------------------------------
	// 3. Bottom Status Bar + Close Button (matching OBS/Tuna dialogs)
	// ------------------------------------------------------------------------
	void *bottomRow = g_qt.CreateHBoxLayout(nullptr);
	st->lblStatus = g_qt.CreateLabel("就绪", dlg);
	g_qt.QLabel_setWordWrap(st->lblStatus, true);
	g_qt.QBoxLayout_addWidget(bottomRow, st->lblStatus, 1, 0);

	st->btnClose = g_qt.CreatePushButton("关闭", dlg);
	g_qt.QWidget_setMinimumWidth(st->btnClose, 80);
	g_qt.ConnectButtonClicked(st->btnClose, on_close_clicked, st);
	g_qt.QBoxLayout_addWidget(bottomRow, st->btnClose, 0, 0);
	g_qt.QBoxLayout_addLayout(rootLay, bottomRow, 0);

	st->dialog = dlg;
	UpdateViewMode(st);
	UpdateRoomInfoUI(st, true);
	if (!st->rtmpAddr.empty()) g_qt.SetLineEditText(st->editServer, st->rtmpAddr.c_str());
	if (!st->rtmpCode.empty()) g_qt.SetLineEditText(st->editKey, st->rtmpCode.c_str());
}

static void ShowSettingsDialog(bool refreshInfo) {
	if (!g_st) return;
	EnsureQtDialogCreated(g_st);
	if (!g_st->dialog) return;

	if (g_st->creds.IsValid()) {
		if (g_st->mode == UiMode::LoginQr) {
			g_st->mode = UiMode::Settings;
			UpdateViewMode(g_st);
		}
		if (refreshInfo) FetchRoomInfoAsync(g_st);
	} else {
		if (!g_st->hasQrImage) {
			StartLoginQrAsync(g_st);
		}
	}

	MaskKey(g_st);
	g_qt.QWidget_show(g_st->dialog);
	ScheduleSync(g_st);
	g_qt.QWidget_raise(g_st->dialog);
	g_qt.QWidget_activateWindow(g_st->dialog);
}

// ============================================================================
// Hidden Message-Only Window (thread-safe dispatch to Qt main thread)
// ============================================================================

static bool SameRoom(const BiliRoomInfo &a, const BiliRoomInfo &b) {
	return a.ok && b.ok && a.room_id == b.room_id && a.live_status == b.live_status &&
	       a.area_v2_id == b.area_v2_id && a.title == b.title &&
	       a.area_v2_name == b.area_v2_name && a.area_v2_parent_name == b.area_v2_parent_name;
}

static void ClearStream(BiliState *st) {
	MaskKey(st);
	st->rtmpAddr.clear();
	st->rtmpCode.clear();
	st->streamMatched = false;
	if (st->editServer) g_qt.SetLineEditText(st->editServer, "");
	if (st->editKey) g_qt.SetLineEditText(st->editKey, "");
}

static void StartLinkedStream(BiliState *st) {
	if (st->startRequested || g_api.obs_frontend_streaming_active()) return;
	if (!st->startWithObs || !st->creds.linked) {
		SetStatus(st, "B 站已开播，请点击 OBS「开始直播」推流。");
		return;
	}
	st->startRequested = true;
	SyncDockButton(st);
	SetStatus(st, "B 站已开播，正在启动 OBS 推流…");
	SetTimer(st->msgHwnd, TIMER_START, 30000, nullptr);
	g_api.obs_frontend_streaming_start();
}

static void StreamEvent(BiliState *st, int event) {
	switch (event) {
	case OBS_FRONTEND_EVENT_STREAMING_STARTING:
		if (st->intent == Intent::LinkedStop || st->intent == Intent::Start)
			st->intent = Intent::None;
		st->pendingStop = st->stopping = st->streamMatched = false;
		KillTimer(st->msgHwnd, TIMER_STOP);
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
		st->startRequested = false;
		KillTimer(st->msgHwnd, TIMER_START);
		st->streamMatched = st->room.live_status == 1 && MatchesService(st->rtmpAddr, st->rtmpCode);
		if (st->streamMatched) SetStatus(st, "OBS 已开始向 B 站推流");
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPING:
		st->stopping = st->creds.linked && st->streamMatched &&
			MatchesService(st->rtmpAddr, st->rtmpCode);
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
		KillTimer(st->msgHwnd, TIMER_START);
		if (st->startRequested) {
			ShowSettingsDialog(false);
			SetStatus(st, "OBS 推流未成功启动，请检查设置。B 站仍可能处于开播状态。");
		}
		st->startRequested = false;
		// A disconnect or failed start without STOPPING must never close the room.
		if (st->stopping && st->creds.linked && st->streamMatched) {
			st->pendingStop = true;
			SetTimer(st->msgHwnd, TIMER_STOP, 250, nullptr);
		}
		st->stopping = st->streamMatched = false;
		break;
	}
	UpdateRoomInfoUI(st);
}

static LRESULT CALLBACK MsgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	BiliState *st = g_st;

	switch (msg) {
	case WM_TIMER:
		if (!st || hwnd != st->msgHwnd) return 0;
		if (wp == TIMER_MASK) MaskKey(st);
		if (wp == TIMER_SYNC && st->mode == UiMode::Settings)
			FetchRoomInfoAsync(st, true);
		if (wp == TIMER_START && st->startRequested) {
			KillTimer(hwnd, TIMER_START);
			st->startRequested = false;
			SyncDockButton(st);
			if (!g_api.obs_frontend_streaming_active()) {
				ShowSettingsDialog(false);
				SetStatus(st, "OBS 尚未开始推流，请检查 OBS 状态或手动推流。");
			}
		}
		if (wp == TIMER_STOP && st->pendingStop && !st->busy && !st->fetching) {
			KillTimer(hwnd, TIMER_STOP);
			st->pendingStop = false;
			if (st->creds.linked && st->room.live_status == 1 &&
			    !g_api.obs_frontend_streaming_active() && MatchesService(st->rtmpAddr, st->rtmpCode))
				CheckLiveState(st, Intent::LinkedStop);
			else
				SyncDockButton(st);
		}
		if (wp == TIMER_QR_POLL && st && st->mode == UiMode::LoginQr && !st->polling && !st->currentQrKey.empty()) {
			if (!st->dialog || !g_qt.QWidget_isVisible(st->dialog)) {
				EndQrPolling(st);
				return 0;
			}
			st->polling = true;
			std::string key = st->currentQrKey;
			st->tasks.Submit([generation = st->generation, hwnd, key]() {
				auto *res = new BiliQrPollResult(BiliApi::PollLoginQr(key));
				if (!PostMessageW(hwnd, WM_BILI_QR_POLL_DONE, generation, (LPARAM)res)) delete res;
			});
		}
		return 0;

	case WM_BILI_QR_READY: {
		std::unique_ptr<BiliQrLoginSession> res((BiliQrLoginSession *)lp);
		if (!st || wp != st->generation || st->mode != UiMode::LoginQr) return 0;
		st->qrLoading = false;
		if (!st->dialog || !g_qt.QWidget_isVisible(st->dialog)) {
			EndQrPolling(st);
			return 0;
		}
		if (!res->ok) {
			SetStatus(st, "获取二维码失败：" + res->error);
			return 0;
		}
		st->currentQrKey = res->qrcode_key;
		RenderQrToLabel(st, res->url);
		if (!st->hasQrImage) {
			st->currentQrKey.clear();
			SetStatus(st, "二维码生成失败，请点击刷新");
			return 0;
		}
		SetStatus(st, "等待扫码…");
		SetTimer(hwnd, TIMER_QR_POLL, 2000, nullptr);
		return 0;
	}

	case WM_BILI_QR_POLL_DONE: {
		std::unique_ptr<BiliQrPollResult> res((BiliQrPollResult *)lp);
		if (!st || wp != st->generation || st->mode != UiMode::LoginQr) return 0;
		st->polling = false;
		if (!st->dialog || !g_qt.QWidget_isVisible(st->dialog)) {
			EndQrPolling(st);
			return 0;
		}
		if (res->code == 86090 || res->code == 86101) {
			if (st->qrFailures) {
				st->qrFailures = 0;
				SetTimer(hwnd, TIMER_QR_POLL, 2000, nullptr);
				SetStatus(st, "等待扫码…");
			}
		}
		if (res->code == 0 && res->creds.IsValid()) {
			ResetRequests(st);
			st->creds = res->creds;
			st->expired = false;
			ScheduleSync(st);
			if (!BiliApi::SaveCredentials(st->creds))
				MessageBoxW(hwnd, L"无法保存登录凭证，下次启动需要重新扫码。", L"B站直播", MB_ICONWARNING);
			st->mode = UiMode::Settings;
			UpdateViewMode(st);
			SetStatus(st, "登录成功！正在获取直播间信息...");
			FetchRoomInfoAsync(st);
		} else if (res->code == 86090) {
			SetStatus(st, "已扫码，请在手机上点击确认登录...");
		} else if (res->code == 86038) {
			EndQrPolling(st);
			SetStatus(st, "二维码已过期，请点击「刷新二维码」");
		} else if (res->code != 86101) {
			if (++st->qrFailures >= 3) {
				EndQrPolling(st);
				SetStatus(st, "扫码状态获取失败，请检查网络并刷新二维码");
			} else {
				SetTimer(hwnd, TIMER_QR_POLL, 4000 * st->qrFailures, nullptr);
				SetStatus(st, "扫码状态获取失败，正在重试…");
			}
		}
		return 0;
	}

	case WM_BILI_ROOM_INFO_DONE: {
		std::unique_ptr<BiliRoomInfo> res((BiliRoomInfo *)lp);
		if (!st || wp != st->generation) return 0;
		st->fetching = false;
		const Intent intent = st->intent;
		if (HandleExpired(st, res->code)) {
			if (intent == Intent::LinkedStop)
				MessageBoxW(nullptr, L"OBS 已停止推流，登录已失效。请重新登录并确认 B 站直播间是否已关闭。", L"B站直播", MB_ICONWARNING);
			return 0;
		}
		if (st->refetch && intent != Intent::None && !st->pendingStop && !st->stopping && !st->startRequested) {
			st->refetch = false;
			FetchRoomInfoAsync(st);
			return 0;
		}
		st->refetch = false;
		st->intent = Intent::None;
		bool quiet = st->backgroundFetch && intent == Intent::None;
		if (!res->ok) {
			st->failures = (std::min)(st->failures + 1, 5u);
			ScheduleSync(st);
			st->syncFailed = true;
			if (!st->room.ok) {
				st->room = *res;
				UpdateRoomInfoUI(st);
			}
			SyncDockButton(st);
			if (!quiet || !st->room.ok) SetStatus(st, "获取直播间信息失败：" + res->error);
			else if (st->lblRoomInfo) g_qt.SetLabelText(st->lblRoomInfo, "同步失败，保留上次状态");
			if (intent != Intent::None) {
				std::string msg = intent == Intent::LinkedStop ?
					"OBS 已停推，无法确认 B 站是否已关播，请检查直播间。" : "未能确认直播状态，本次操作已取消。";
				MessageBoxW(nullptr, Utf8ToW(msg + "\n" + res->error).c_str(), L"B站直播", MB_ICONWARNING);
			}
			return 0;
		}

		const bool changedRoom = st->room.ok && st->room.room_id != res->room_id;
		st->failures = 0;
		if (quiet && !st->syncFailed && SameRoom(st->room, *res)) {
			ScheduleSync(st);
			return 0;
		}
		st->syncFailed = false;
		bool replaceTitle = !st->room.ok || changedRoom || !st->editTitle ||
			g_qt.GetLineEditText(st->editTitle) == st->room.title;
		if (changedRoom || res->live_status != 1) ClearStream(st);
		st->room = std::move(*res);
		ScheduleSync(st);
		UpdateRoomInfoUI(st, replaceTitle);
		if (!quiet) SetStatus(st, "直播间信息已就绪");
		if (intent == Intent::None || st->stopping || st->pendingStop) return 0;
		if (changedRoom) {
			SetStatus(st, "直播间已变化，请确认后重新操作");
			return 0;
		}
		bool live = st->room.live_status == 1;
		if (intent == Intent::Start) {
			if (!live) StartLiveAsync(st);
			else SetStatus(st, "直播间已经开播");
		} else if (!live) {
			SetStatus(st, "直播间已经停播");
		} else if (intent == Intent::LinkedStop) {
			if (st->creds.linked && !g_api.obs_frontend_streaming_active() &&
			    MatchesService(st->rtmpAddr, st->rtmpCode)) {
				st->linkedStopRequest = true;
				StopLiveAsync(st);
			}
		} else if (st->creds.linked && st->streamMatched && g_api.obs_frontend_streaming_active() &&
		           MatchesService(st->rtmpAddr, st->rtmpCode)) {
			g_api.obs_frontend_streaming_stop();
		} else {
			StopLiveAsync(st);
		}
		return 0;
	}

	case WM_BILI_TITLE_DONE: {
		std::unique_ptr<BiliSimpleResult> res((BiliSimpleResult *)lp);
		if (!st || wp != st->generation) return 0;
		st->busy = false;
		if (HandleExpired(st, res->code)) return 0;
		if (st->btnSaveTitle) g_qt.QWidget_setEnabled(st->btnSaveTitle, true);
		SyncDockButton(st);
		SetStatus(st, res->ok ? "直播间标题修改成功" : ("修改标题失败：" + res->error));
		return 0;
	}

	case WM_BILI_AREA_LIST_DONE: {
		std::unique_ptr<BiliAreaListResult> res((BiliAreaListResult *)lp);
		if (!st || wp != st->generation) return 0;
		st->areaListLoading = false;
		if (res->ok) {
			st->displayedSubAreas.clear();
			st->areaParents = std::move(res->parents);
			st->areaListLoaded = true;
			PopulateAreaPickerDialog(st);
		} else {
			if (st->listSubArea) {
				g_qt.QListWidget_clear(st->listSubArea);
				g_qt.ListWidgetInsertItem(st->listSubArea, 0, ("加载失败：" + res->error).c_str());
			}
			SetStatus(st, "获取分区列表失败：" + res->error);
		}
		return 0;
	}

	case WM_BILI_AREA_UPDATE_DONE: {
		std::unique_ptr<BiliSimpleResult> res((BiliSimpleResult *)lp);
		if (!st || wp != st->generation) return 0;
		st->busy = false;
		if (HandleExpired(st, res->code)) return 0;
		if (st->btnChangeArea) g_qt.QWidget_setEnabled(st->btnChangeArea, true);
		if (res->ok) {
			st->room.area_v2_id = st->pendingArea.id;
			st->room.area_v2_name = st->pendingArea.name;
			st->room.area_v2_parent_name = st->pendingArea.parent_name;
			UpdateRoomInfoUI(st);
			SetStatus(st, "直播分区已切换为：" + FormatAreaDisplay(st->room));
		} else {
			SyncDockButton(st);
			SetStatus(st, "修改分区失败：" + res->error);
		}
		return 0;
	}

	case WM_BILI_START_DONE: {
		std::unique_ptr<BiliStartLiveResult> res((BiliStartLiveResult *)lp);
		if (!st || wp != st->generation) return 0;
		st->busy = false;
		if (HandleExpired(st, res->code)) return 0;

		if (res->ok) {
			MaskKey(st);
			st->rtmpAddr = res->rtmp_addr;
			st->rtmpCode = res->rtmp_code;
			if (st->editServer) g_qt.SetLineEditText(st->editServer, st->rtmpAddr.c_str());
			if (st->editKey) g_qt.SetLineEditText(st->editKey, st->rtmpCode.c_str());
			st->room.live_status = 1;
			ScheduleSync(st);
			UpdateRoomInfoUI(st);

			if (ApplyObsRtmpSettingsOnly(st->rtmpAddr, st->rtmpCode)) {
				StartLinkedStream(st);
			} else {
				ShowSettingsDialog(false);
				SetStatus(st, "B 站已开播，自动填入失败。请复制服务器和推流码到 OBS「设置 → 直播」。");
			}
			if (g_api.blog) g_api.blog(LOG_INFO, "[obs-bili-live] B站开播成功 (room_id=%lld)", (long long)st->room.room_id);
		} else if (res->need_face_auth && !res->face_auth_qr.empty()) {
			SyncDockButton(st);
			EnsureQtDialogCreated(st);
			st->mode = UiMode::FaceAuthQr;
			RenderQrToLabel(st, res->face_auth_qr);
			UpdateViewMode(st);
			SetStatus(st, "需要手机 B 站 APP 扫码完成人脸识别，完成后点击「已完成认证，立即开播」");
			if (st->dialog) {
				g_qt.QWidget_show(st->dialog);
				g_qt.QWidget_raise(st->dialog);
				g_qt.QWidget_activateWindow(st->dialog);
			}
		} else if (res->need_voucher) {
			SyncDockButton(st);
			SetStatus(st, res->error);
			MessageBoxW(nullptr,
				L"触发 B 站风控验证码。\n将为您在浏览器打开 B 站开播中心，请手动完成验证后再点击「开始B站直播」。",
				L"需要完成风控验证", MB_OK | MB_ICONINFORMATION);
			ShellExecuteW(nullptr, L"open", L"https://link.bilibili.com/p/center/index#/my-room/start-live", nullptr, nullptr, SW_SHOWNORMAL);
		} else {
			SyncDockButton(st);
			SetStatus(st, "开播失败：" + res->error);
			MessageBoxW(nullptr, Utf8ToW("开启 B 站直播失败：\n" + res->error).c_str(), L"开始B站直播", MB_OK | MB_ICONWARNING);
		}
		return 0;
	}

	case WM_BILI_STOP_DONE: {
		std::unique_ptr<BiliSimpleResult> res((BiliSimpleResult *)lp);
		if (!st || wp != st->generation) return 0;
		st->busy = false;
		bool linkedStop = st->linkedStopRequest;
		st->linkedStopRequest = false;
		if (HandleExpired(st, res->code)) {
			if (linkedStop)
				MessageBoxW(nullptr, L"OBS 已停止推流，登录已失效。请重新登录并确认 B 站直播间是否已关闭。", L"B站直播", MB_ICONWARNING);
			return 0;
		}

		if (res->ok) {
			st->room.live_status = 0;
			ScheduleSync(st);
			ClearStream(st);
			UpdateRoomInfoUI(st);
			SetStatus(st, "B 站直播已停止。");
			if (g_api.blog) g_api.blog(LOG_INFO, "[obs-bili-live] B站已停播 (room_id=%lld)", (long long)st->room.room_id);
		} else {
			SyncDockButton(st);
			SetStatus(st, "停止直播失败：" + res->error);
			std::string warning = linkedStop ? "OBS 已停止推流，B 站可能仍在直播。请检查直播间并手动停播。" : "停止 B 站直播失败";
			MessageBoxW(nullptr, Utf8ToW(warning + "\n" + res->error).c_str(), L"停止B站直播", MB_OK | MB_ICONWARNING);
		}
		return 0;
	}
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ShutdownRequests(BiliState *st) {
	ResetRequests(st);
	BiliApi::BeginShutdown();
	st->tasks.Stop();
	BiliApi::CloseSession();
	if (!st->msgHwnd) return;
	// Release posted payloads through the stale-generation branches.
	MSG msg;
	while (PeekMessageW(&msg, st->msgHwnd, WM_BILI_QR_READY, WM_BILI_STOP_DONE, PM_REMOVE))
		MsgWndProc(msg.hwnd, msg.message, msg.wParam, msg.lParam);
	DestroyWindow(st->msgHwnd);
	st->msgHwnd = nullptr;
}

static void EnsureMessagePumpCreated() {
	if (!g_st) g_st = new BiliState();
	if (!g_st->tasks.Ready()) {
		g_api.blog(LOG_ERROR, "[obs-bili-live] 无法初始化网络任务队列");
		delete g_st;
		g_st = nullptr;
		return;
	}
	if (g_st->msgHwnd && IsWindow(g_st->msgHwnd)) return;

	static bool registered = false;
	const wchar_t *cls = L"ObsBiliLiveMsgPumpClass";
	if (!registered) {
		WNDCLASSEXW wc = {};
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = MsgWndProc;
		wc.hInstance = g_hInst;
		wc.lpszClassName = cls;
		RegisterClassExW(&wc);
		registered = true;
	}
	g_st->msgHwnd = CreateWindowExW(0, cls, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);

	if (BiliApi::LoadCredentials(g_st->creds)) {
		ScheduleSync(g_st);
		g_st->mode = UiMode::Settings;
		FetchRoomInfoAsync(g_st);
	} else {
		g_st->mode = UiMode::LoginQr;
	}
}

static void on_tools_menu_clicked(void *private_data);

static void InjectControlsDockButton() {
	if (!g_st || g_st->dockBtn || !g_qt.Init()) return;

	void *mainWin = g_api.obs_frontend_get_main_window();
	if (!mainWin) return;

	void *streamBtn = g_qt.FindChildByName(mainWin, "streamButton");
	if (!streamBtn) return;

	void *parentWidget = g_qt.QWidget_parentWidget(streamBtn);
	if (!parentWidget) return;
	void *layout = g_qt.QWidget_layout(parentWidget);
	if (!layout) return;

	void *btn = g_qt.CreatePushButton("开始B站直播", parentWidget);
	if (!btn) return;

	g_qt.SetObjectName(btn, "biliStartLiveButton");
	g_qt.QAbstractButton_setCheckable(btn, true);
	g_qt.QAbstractButton_setChecked(btn, false);
	g_qt.QBoxLayout_insertWidget(layout, 1, btn, 0, 0);
	g_qt.ConnectButtonClicked(btn, on_dock_btn_clicked, g_st);
	g_qt.QWidget_show(btn);

	g_st->dockBtn = btn;
	SyncDockButton(g_st);

	// Insert "B站直播设置" shortcut button directly below "开始B站直播" (index 2)
	void *setBtn = g_qt.CreatePushButton("B站直播设置", parentWidget);
	if (setBtn) {
		g_qt.SetObjectName(setBtn, "biliSettingsButton");
		g_qt.QBoxLayout_insertWidget(layout, 2, setBtn, 0, 0);
		g_qt.ConnectButtonClicked(setBtn, on_tools_menu_clicked, nullptr);
		g_qt.QWidget_show(setBtn);
		g_st->dockSettingsBtn = setBtn;
	}

	if (g_api.blog) g_api.blog(LOG_INFO, "[obs-bili-live] 已在控制按钮面板注入「开始B站直播」与「B站直播设置」按钮");
}

static void on_frontend_event(int event, void *private_data) {
	(void)private_data;
	if (event >= OBS_FRONTEND_EVENT_STREAMING_STARTING && event <= OBS_FRONTEND_EVENT_STREAMING_STOPPED) {
		if (g_st && g_st->msgHwnd) StreamEvent(g_st, event);
	} else if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
		EnsureMessagePumpCreated();
		InjectControlsDockButton();
	} else if (event == OBS_FRONTEND_EVENT_EXIT) {
		if (g_st) {
			ShutdownRequests(g_st);
			if (g_st->dialog && g_qt.loaded) {
				g_qt.QObject_deleteLater(g_st->dialog);
				g_st->dialog = nullptr;
			}
			if (g_st->dockBtn && g_qt.loaded) {
				g_qt.QObject_deleteLater(g_st->dockBtn);
				g_st->dockBtn = nullptr;
			}
			if (g_st->dockSettingsBtn && g_qt.loaded) {
				g_qt.QObject_deleteLater(g_st->dockSettingsBtn);
				g_st->dockSettingsBtn = nullptr;
			}
		}
	}
}

static void on_tools_menu_clicked(void *private_data) {
	(void)private_data;
	EnsureMessagePumpCreated();
	ShowSettingsDialog(true);
}

// ============================================================================
// OBS Plugin Exports
// ============================================================================

extern "C" {

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved) {
	(void)lpReserved;
	if (fdwReason == DLL_PROCESS_ATTACH) g_hInst = hinstDLL;
	return TRUE;
}

OBS_EXPORT void obs_module_set_pointer(obs_module_t *module) { g_obs_module = module; }
OBS_EXPORT uint32_t obs_module_ver(void) { return LIBOBS_API_VER; }
OBS_EXPORT const char *obs_module_name(void) { return "开始B站直播 (Bilibili Live)"; }
OBS_EXPORT const char *obs_module_description(void) {
	return "在 OBS 控制面板添加「开始B站直播」按钮，在工具栏提供原生 OBS 样式的 B 站直播设置窗口。";
}
OBS_EXPORT const char *obs_module_author(void) { return ""; }

OBS_EXPORT bool obs_module_load(void) {
	if (!g_api.Init()) return false;
	g_api.obs_frontend_add_tools_menu_item("B站直播设置", on_tools_menu_clicked, nullptr);
	g_api.obs_frontend_add_event_callback(on_frontend_event, nullptr);
	g_api.blog(LOG_INFO, "[obs-bili-live] 插件已加载 (原生 Qt6 OBS 样式)");
	return true;
}

OBS_EXPORT void obs_module_unload(void) {
	if (g_api.obs_frontend_remove_event_callback) {
		g_api.obs_frontend_remove_event_callback(on_frontend_event, nullptr);
	}
	if (g_st) {
		ShutdownRequests(g_st);
		UnregisterClassW(L"ObsBiliLiveMsgPumpClass", g_hInst);
		delete g_st;
		g_st = nullptr;
	}
}

} // extern "C"
