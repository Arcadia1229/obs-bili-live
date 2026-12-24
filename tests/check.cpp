#include "plugin_main.cpp"
#undef NDEBUG
#include <cassert>
#include <fstream>
#include <future>
int main() {
	assert(BiliApi::GetConfigPath() == "fixture.ini");
	assert(BiliApi::ClearCredentials());
	BiliCredentials c;
	assert(!BiliApi::LoadCredentials(c));
	std::ofstream("fixture.ini") << "SESSDATA=dummy=1\nbili_jct=test123\nDedeUserID=123\nauto_start_obs_stream=0\n";
	assert(BiliApi::LoadCredentials(c));
	assert(c.sessdata=="dummy=1" && c.bili_jct=="test123" && !c.auto_start_obs_stream);
	{
		std::ifstream f("fixture.ini",std::ios::binary);
		std::string bytes((std::istreambuf_iterator<char>(f)), {});
		assert(bytes.find("dummy=1")==std::string::npos);
	}
	assert(BiliApi::LoadCredentials(c) && c.dede_userid=="123" && c.sessdata=="dummy=1");
	std::ofstream("fixture.ini") << "bad";
	assert(!BiliApi::LoadCredentials(c) && !c.IsValid());
	assert(BiliApi::ClearCredentials());
	puts("DPAPI migration, round trip, corruption and deletion OK");
	BiliState state;
	g_st=&state;
	std::promise<void> entered, release;
	state.tasks.Submit([&]{entered.set_value();release.get_future().wait();});
	entered.get_future().wait();
	state.tasks.Submit([]{abort();});
	auto old=state.generation;
	ResetRequests(&state);
	release.set_value();
	MsgWndProc(nullptr,WM_BILI_ROOM_INFO_DONE,old,(LPARAM)new BiliRoomInfo{true,42});
	assert(!state.room.ok);
	ShutdownRequests(&state);
	ShutdownRequests(&state);
	puts("queue cancellation, stale message, repeated shutdown OK");
}
