#pragma once

#include <string>
#include <vector>
#include <stdint.h>

struct BiliCredentials {
	std::string sessdata;
	std::string bili_jct;
	std::string dede_userid;
	bool linked = false;

	bool IsValid() const {
		return !sessdata.empty() && !bili_jct.empty();
	}

	std::string ToCookieHeader() const {
		std::string c = "SESSDATA=" + sessdata + "; bili_jct=" + bili_jct;
		if (!dede_userid.empty()) {
			c += "; DedeUserID=" + dede_userid;
		}
		return c;
	}
};

struct BiliQrLoginSession {
	bool ok = false;
	std::string url;
	std::string qrcode_key;
	std::string error;
};

struct BiliQrPollResult {
	int code = -1; // 0=success, 86101=waiting, 86090=scanned, 86038=expired
	std::string message;
	BiliCredentials creds;
};

struct BiliRoomInfo {
	bool ok = false;
	int64_t room_id = 0;
	int64_t area_v2_id = 0;
	int live_status = 0; // 0=offline, 1=live, 2=round
	std::string title;
	std::string area_v2_name;
	std::string area_v2_parent_name;
	int code = -1;
	std::string error;
};

struct BiliStartLiveResult {
	bool ok = false;
	int code = -1;
	std::string rtmp_addr;
	std::string rtmp_code;
	bool need_face_auth = false;
	std::string face_auth_qr;
	bool need_voucher = false;
	std::string error;
};

struct BiliSimpleResult {
	bool ok = false;
	int code = -1;
	std::string error;
};

struct BiliSubArea {
	int64_t id = 0;
	std::string name;
	int64_t parent_id = 0;
	std::string parent_name;
};

struct BiliParentArea {
	int64_t id = 0;
	std::string name;
	std::vector<BiliSubArea> children;
};

struct BiliAreaListResult {
	bool ok = false;
	std::vector<BiliParentArea> parents;
	std::string error;
};

class BiliApi {
public:
	static void BeginShutdown();
	static void CloseSession();
	static std::string GetConfigPath();
	static bool LoadCredentials(BiliCredentials &out);
	static bool SaveCredentials(const BiliCredentials &creds);
	static bool ClearCredentials();

	static BiliQrLoginSession GenerateLoginQr();
	static BiliQrPollResult PollLoginQr(const std::string &qrcode_key);

	static BiliRoomInfo GetRoomInfo(const BiliCredentials &creds);
	static BiliSimpleResult UpdateRoomTitle(const BiliCredentials &creds, int64_t room_id, const std::string &title);
	static BiliAreaListResult GetAreaList();
	static BiliSimpleResult UpdateRoomArea(const BiliCredentials &creds, int64_t room_id, int64_t area_id);
	static BiliStartLiveResult StartLive(const BiliCredentials &creds, int64_t room_id, int64_t area_v2);
	static BiliSimpleResult StopLive(const BiliCredentials &creds, int64_t room_id);
};
