#include "plugin_main.cpp"
#undef NDEBUG
#include <cassert>
#include <fstream>
#include <future>
#include <atomic>
int main() {
	assert(BiliApi::GetConfigPath() == "fixture.ini");
	assert(BiliApi::ClearCredentials());
	BiliCredentials c;
	assert(!BiliApi::LoadCredentials(c));
	std::ofstream("fixture.ini") << "SESSDATA=dummy=1\nbili_jct=test123\nDedeUserID=123\nauto_start_obs_stream=1\n";
	assert(BiliApi::LoadCredentials(c));
	assert(c.sessdata=="dummy=1" && c.bili_jct=="test123" && !c.linked);
	{
		std::ifstream f("fixture.ini",std::ios::binary);
		std::string bytes((std::istreambuf_iterator<char>(f)), {});
		assert(bytes.find("dummy=1")==std::string::npos);
	}
	assert(BiliApi::LoadCredentials(c) && c.dede_userid=="123" && c.sessdata=="dummy=1");
	std::ofstream("fixture.ini") << "bad";
	assert(!BiliApi::LoadCredentials(c) && !c.IsValid());
	assert(BiliApi::ClearCredentials());
	for (int options = 0; options < 4; ++options) {
		std::ofstream("fixture.ini") << "SESSDATA=fake\nbili_jct=fake\nlinked_start=" << (options & 1)
		                             << "\nlinked_stop=" << (options >> 1) << "\n";
		assert(BiliApi::LoadCredentials(c) && c.linked == (options == 3));
		assert(BiliApi::ClearCredentials());
	}
	puts("DPAPI round trip and all four old linkage combinations OK");
	assert(SyncDelay(true, false, 0) == 15000);
	assert(SyncDelay(false, true, 0) == 30000);
	assert(SyncDelay(false, false, 0) == 120000);
	assert(SyncDelay(false, true, 1) == 60000);
	assert(SyncDelay(false, false, 4) == 300000);
	BiliState state;
	g_st=&state;
	std::atomic<int> next{0};
	std::promise<void> drained;
	for (int i = 0; i < 5000; ++i)
		state.tasks.Submit([&, i] { assert(next.fetch_add(1) == i); });
	state.tasks.Submit([&] { drained.set_value(); });
	assert(drained.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready);
	assert(next == 5000);
	puts("5000 queued tasks in order OK");
	std::promise<void> entered, release;
	state.tasks.Submit([&]{entered.set_value();release.get_future().wait();});
	entered.get_future().wait();
	state.tasks.Submit([]{abort();});
	auto old=state.generation;
	ResetRequests(&state);
	release.set_value();
	MsgWndProc(nullptr,WM_BILI_ROOM_INFO_DONE,old,(LPARAM)new BiliRoomInfo{true,42});
	assert(!state.room.ok);
	// Substitute OBS calls. The worker is blocked, so no network task can run.
	std::promise<void> blocked, unblock;
	state.tasks.Submit([&]{blocked.set_value();unblock.get_future().wait();});
	blocked.get_future().wait();
	state.msgHwnd = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
	assert(state.msgHwnd);
	static int starts = 0, stops = 0;
	static bool active = false, sameService = true;
	g_api.obs_frontend_streaming_start = [] { ++starts; };
	g_api.obs_frontend_streaming_stop = [] { ++stops; };
	g_api.obs_frontend_streaming_active = [] { return active; };
	g_api.obs_frontend_get_streaming_service = [] { return (obs_service_t *)1; };
	g_api.obs_service_get_settings = [](const obs_service_t *) { return (obs_data_t *)1; };
	g_api.obs_data_get_string = [](obs_data_t *, const char *key) {
		return !strcmp(key, "server") ? "test" : sameService ? "key" : "other";
	};
	g_api.obs_data_release = [](obs_data_t *) {};
	state.creds = {"fake", "test", "42"};
	state.room.ok = true;
	state.room.room_id = 42;
	state.room.live_status = 1;
	state.rtmpAddr = "test";
	state.rtmpCode = "key";
	StartLinkedStream(&state);
	assert(!starts);
	state.startWithObs = state.creds.linked = true;
	StartLinkedStream(&state);
	StartLinkedStream(&state);
	assert(starts == 1);
	auto event = [&](int e) {
		active = e != OBS_FRONTEND_EVENT_STREAMING_STOPPED;
		on_frontend_event(e, nullptr);
	};
	event(OBS_FRONTEND_EVENT_STREAMING_STARTED);
	state.creds.linked = false;
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPING);
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPED);
	assert(!state.pendingStop);
	state.creds.linked = true;
	event(OBS_FRONTEND_EVENT_STREAMING_STARTED);
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPED);
	assert(!state.pendingStop);
	sameService = false;
	event(OBS_FRONTEND_EVENT_STREAMING_STARTED);
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPING);
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPED);
	assert(!state.pendingStop);
	sameService = true;
	event(OBS_FRONTEND_EVENT_STREAMING_STARTED);
	auto finishCheck = [&] {
		assert(state.fetching);
		state.tasks.CancelPending();
		MsgWndProc(state.msgHwnd, WM_BILI_ROOM_INFO_DONE, state.generation, (LPARAM)new BiliRoomInfo(state.room));
	};
	FetchRoomInfoAsync(&state, true);
	on_dock_btn_clicked(&state);
	assert(stops == 0 && state.refetch);
	finishCheck();
	assert(stops == 0 && state.intent == Intent::Stop);
	finishCheck();
	assert(stops == 1);
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPING);
	event(OBS_FRONTEND_EVENT_STREAMING_STOPPED);
	assert(state.pendingStop);
	MsgWndProc(state.msgHwnd, WM_TIMER, TIMER_STOP, 0);
	assert(state.intent == Intent::LinkedStop);
	finishCheck();
	assert(state.busy && !state.pendingStop);
	state.tasks.CancelPending();
	state.busy = false;
	state.room.live_status = 0;
	on_dock_btn_clicked(&state);
	assert(state.intent == Intent::Start && state.fetching);
	state.room.live_status = 1;
	finishCheck();
	assert(!state.busy && starts == 1 && stops == 1);
	assert(!HandleExpired(&state, -1) && state.creds.IsValid());
	auto *expired = new BiliRoomInfo;
	expired->code = -101;
	MsgWndProc(state.msgHwnd, WM_BILI_ROOM_INFO_DONE, state.generation, (LPARAM)expired);
	assert(!state.creds.IsValid() && state.expired && state.rtmpCode.empty());
	puts("Adaptive sync, preflight and login expiry OK");
	unblock.set_value();
	ShutdownRequests(&state);
	ShutdownRequests(&state);
	puts("Opt-in start, stop, disconnect and target matching OK");
	puts("queue cancellation, stale message, repeated shutdown OK");
}
