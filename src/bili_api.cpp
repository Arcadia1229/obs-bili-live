#include "bili_api.h"
#include "md5.h"

#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace {

std::wstring Utf8ToWide(const std::string &s) {
	if (s.empty()) return L"";
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	if (n <= 0) return L"";
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}

std::string WideToUtf8(const std::wstring &w) {
	if (w.empty()) return "";
	int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
	if (n <= 0) return "";
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
	return s;
}

std::string UrlEncode(const std::string &s) {
	std::string out;
	out.reserve(s.size() * 2);
	for (unsigned char c : s) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
		    c == '-' || c == '_' || c == '.' || c == '~') {
			out.push_back((char)c);
		} else if (c == ' ') {
			out.push_back('+');
		} else {
			char hex[4];
			snprintf(hex, sizeof(hex), "%%%02X", c);
			out += hex;
		}
	}
	return out;
}

std::string UrlDecode(const std::string &s) {
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '%' && i + 2 < s.size()) {
			unsigned v = 0;
			if (sscanf(s.substr(i + 1, 2).c_str(), "%x", &v) == 1) {
				out.push_back((char)v);
				i += 2;
				continue;
			}
		} else if (s[i] == '+') {
			out.push_back(' ');
			continue;
		}
		out.push_back(s[i]);
	}
	return out;
}

struct HttpResponse {
	bool ok = false;
	DWORD status = 0;
	std::string body;
	std::vector<std::string> set_cookies;
	std::string error;
};

// Accessed by the serialized request queue. Shutdown waits for its last callback.
HINTERNET session = nullptr;
std::atomic<bool> shuttingDown{false};

HttpResponse HttpRequest(
	const std::wstring &method,
	const std::wstring &host,
	const std::wstring &path,
	const std::string &cookie,
	const std::string &post_body = "",
	const std::wstring &content_type = L"",
	bool collectCookies = false)
{
	HttpResponse res;
	if (shuttingDown) {
		res.error = "请求已取消";
		return res;
	}

	if (!session) {
		session = WinHttpOpen(
			L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36",
			WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
			WINHTTP_NO_PROXY_NAME,
			WINHTTP_NO_PROXY_BYPASS,
			0);
		if (!session) {
			res.error = "WinHttpOpen 失败";
			return res;
		}

		WinHttpSetTimeouts(session, 3500, 4000, 5000, 7000);
	}

	HINTERNET hConnect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
	if (!hConnect) {
		res.error = "无法连接到 B 站服务器";
		return res;
	}

	HINTERNET hRequest = WinHttpOpenRequest(
		hConnect, method.c_str(), path.c_str(),
		nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		WINHTTP_FLAG_SECURE);
	if (!hRequest) {
		WinHttpCloseHandle(hConnect);
		res.error = "WinHttpOpenRequest 失败";
		return res;
	}

	// Disable automatic cookie handling so we control Cookie & Set-Cookie cleanly
	DWORD flags = WINHTTP_DISABLE_COOKIES;
	if (!WinHttpSetOption(hRequest, WINHTTP_OPTION_DISABLE_FEATURE, &flags, sizeof(flags))) {
		WinHttpCloseHandle(hRequest);
		WinHttpCloseHandle(hConnect);
		res.error = "无法禁用自动 Cookie";
		return res;
	}

	std::wstring headers = L"Referer: https://link.bilibili.com/\r\nOrigin: https://link.bilibili.com\r\n";
	if (!cookie.empty()) {
		headers += L"Cookie: " + Utf8ToWide(cookie) + L"\r\n";
	}
	if (!content_type.empty()) {
		headers += L"Content-Type: " + content_type + L"\r\n";
	}

	BOOL sent = !shuttingDown && WinHttpSendRequest(
		hRequest,
		headers.c_str(), (DWORD)headers.size(),
		post_body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)post_body.data(),
		(DWORD)post_body.size(),
		(DWORD)post_body.size(),
		0);

	if (!sent || shuttingDown || !WinHttpReceiveResponse(hRequest, nullptr)) {
		res.error = "网络请求失败 (错误码: " + std::to_string(GetLastError()) + ")";
		WinHttpCloseHandle(hRequest);
		WinHttpCloseHandle(hConnect);
		return res;
	}

	DWORD statusSize = sizeof(res.status);
	WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
		WINHTTP_HEADER_NAME_BY_INDEX, &res.status, &statusSize, WINHTTP_NO_HEADER_INDEX);

	// Only the QR login endpoint consumes response cookies.
	DWORD cookieIdx = 0;
	while (collectCookies) {
		DWORD len = 0;
		WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_SET_COOKIE, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &len, &cookieIdx);
		if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) break;
		std::wstring buf(len / sizeof(wchar_t), L'\0');
		if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_SET_COOKIE, WINHTTP_HEADER_NAME_BY_INDEX, &buf[0], &len, &cookieIdx)) {
			while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
			res.set_cookies.push_back(WideToUtf8(buf));
		} else {
			break;
		}
	}

	// A fixed buffer avoids querying, allocating and zeroing a string per chunk.
	char buffer[16384];
	DWORD readBytes = 0;
	while (true) {
		if (shuttingDown || !WinHttpReadData(hRequest, buffer, sizeof(buffer), &readBytes)) {
			res.error = "读取响应失败";
			break;
		}
		if (!readBytes) break;
		res.body.append(buffer, readBytes);
	}

	WinHttpCloseHandle(hRequest);
	WinHttpCloseHandle(hConnect);

	if (!res.error.empty()) return res;
	res.ok = (res.status >= 200 && res.status < 300);
	if (!res.ok) {
		res.error = "HTTP 错误 " + std::to_string(res.status);
	}
	return res;
}

// ============================================================================
// Lightweight JSON parser (handles nested objects, strings, \uXXXX, numbers, bools)
// ============================================================================

struct JsonVal {
	enum Type { Null, Bool, Int, String, Object, Array } type = Null;
	bool b = false;
	int64_t i = 0;
	std::string s;
	std::map<std::string, JsonVal> obj;
	std::vector<JsonVal> arr;

	const JsonVal &operator[](const std::string &k) const {
		static const JsonVal empty;
		if (type != Object) return empty;
		auto it = obj.find(k);
		return (it != obj.end()) ? it->second : empty;
	}
};

struct JsonParser {
	const std::string &src;
	size_t pos = 0;

	void SkipWs() {
		while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) pos++;
	}

	bool ParseString(std::string &out) {
		SkipWs();
		if (pos >= src.size() || src[pos] != '"') return false;
		pos++;
		out.clear();
		while (pos < src.size()) {
			char c = src[pos++];
			if (c == '"') return true;
			if (c == '\\' && pos < src.size()) {
				char e = src[pos++];
				switch (e) {
					case '"': out.push_back('"'); break;
					case '\\': out.push_back('\\'); break;
					case '/': out.push_back('/'); break;
					case 'b': out.push_back('\b'); break;
					case 'f': out.push_back('\f'); break;
					case 'n': out.push_back('\n'); break;
					case 'r': out.push_back('\r'); break;
					case 't': out.push_back('\t'); break;
					case 'u':
						if (pos + 4 <= src.size()) {
							unsigned cp = 0;
							sscanf(src.substr(pos, 4).c_str(), "%x", &cp);
							pos += 4;
							if (cp < 0x80) {
								out.push_back((char)cp);
							} else if (cp < 0x800) {
								out.push_back((char)(0xC0 | (cp >> 6)));
								out.push_back((char)(0x80 | (cp & 0x3F)));
							} else {
								out.push_back((char)(0xE0 | (cp >> 12)));
								out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
								out.push_back((char)(0x80 | (cp & 0x3F)));
							}
						}
						break;
					default: out.push_back(e); break;
				}
			} else {
				out.push_back(c);
			}
		}
		return false;
	}

	bool ParseValue(JsonVal &v) {
		SkipWs();
		if (pos >= src.size()) return false;
		char c = src[pos];
		if (c == '"') {
			v.type = JsonVal::String;
			return ParseString(v.s);
		}
		if (c == '{') {
			pos++;
			v.type = JsonVal::Object;
			SkipWs();
			if (pos < src.size() && src[pos] == '}') { pos++; return true; }
			while (pos < src.size()) {
				std::string key;
				if (!ParseString(key)) return false;
				SkipWs();
				if (pos >= src.size() || src[pos] != ':') return false;
				pos++;
				JsonVal child;
				if (!ParseValue(child)) return false;
				v.obj[key] = std::move(child);
				SkipWs();
				if (pos < src.size() && src[pos] == ',') { pos++; continue; }
				if (pos < src.size() && src[pos] == '}') { pos++; return true; }
				return false;
			}
			return false;
		}
		if (c == '[') {
			pos++;
			v.type = JsonVal::Array;
			SkipWs();
			if (pos < src.size() && src[pos] == ']') { pos++; return true; }
			while (pos < src.size()) {
				JsonVal child;
				if (!ParseValue(child)) return false;
				v.arr.push_back(std::move(child));
				SkipWs();
				if (pos < src.size() && src[pos] == ',') { pos++; continue; }
				if (pos < src.size() && src[pos] == ']') { pos++; return true; }
				return false;
			}
			return false;
		}
		if (src.compare(pos, 4, "true") == 0) {
			pos += 4; v.type = JsonVal::Bool; v.b = true; return true;
		}
		if (src.compare(pos, 5, "false") == 0) {
			pos += 5; v.type = JsonVal::Bool; v.b = false; return true;
		}
		if (src.compare(pos, 4, "null") == 0) {
			pos += 4; v.type = JsonVal::Null; return true;
		}
		if (c == '-' || (c >= '0' && c <= '9')) {
			size_t start = pos;
			if (src[pos] == '-') pos++;
			while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') pos++;
			bool isFloat = false;
			if (pos < src.size() && src[pos] == '.') {
				isFloat = true; pos++;
				while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') pos++;
			}
			if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
				isFloat = true; pos++;
				if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) pos++;
				while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') pos++;
			}
			std::string numStr = src.substr(start, pos - start);
			v.type = JsonVal::Int;
			v.i = isFloat ? (int64_t)strtod(numStr.c_str(), nullptr) : strtoll(numStr.c_str(), nullptr, 10);
			return true;
		}
		return false;
	}
};

bool ParseJson(const std::string &s, JsonVal &out) {
	JsonParser p{s, 0};
	return p.ParseValue(out);
}

std::string ExtractQueryParam(const std::string &url, const std::string &key) {
	size_t q = url.find('?');
	if (q == std::string::npos) return "";
	std::string query = url.substr(q + 1);
	size_t start = 0;
	while (start < query.size()) {
		size_t amp = query.find('&', start);
		std::string pair = (amp == std::string::npos) ? query.substr(start) : query.substr(start, amp - start);
		size_t eq = pair.find('=');
		if (eq != std::string::npos && pair.substr(0, eq) == key) {
			return UrlDecode(pair.substr(eq + 1));
		}
		if (amp == std::string::npos) break;
		start = amp + 1;
	}
	return "";
}

std::string ExtractCookieValue(const std::vector<std::string> &set_cookies, const std::string &name) {
	std::string prefix = name + "=";
	for (const auto &sc : set_cookies) {
		if (sc.compare(0, prefix.size(), prefix) == 0) {
			size_t semi = sc.find(';');
			return (semi == std::string::npos) ? sc.substr(prefix.size()) : sc.substr(prefix.size(), semi - prefix.size());
		}
	}
	return "";
}

// Exact port of signParams() from 开播油猴插件.txt
bool BuildSignedBody(const BiliCredentials &creds, std::map<std::string, std::string> params, std::string &outBody, std::string &outErr, int &code) {
	static const char *APP_KEY = "aae92bc66f3edfab";
	static const char *APP_SECRET = "af125a0d5279fd576c1b4418a3e8276d";

	// Only the serialized network queue accesses this non-account-specific value.
	static std::string buildStr;
	static ULONGLONG expires = 0;
	if (GetTickCount64() >= expires) {
		HttpResponse verResp = HttpRequest(
			L"GET",
			L"api.live.bilibili.com",
			L"/xlive/app-blink/v1/liveVersionInfo/getHomePageLiveVersion?system_version=2",
			creds.ToCookieHeader());
		if (!verResp.ok) {
			if (verResp.status == 401) code = -101;
			outErr = "获取直播姬版本号失败: " + verResp.error;
			return false;
		}
		JsonVal verJson;
		if (!ParseJson(verResp.body, verJson) || verJson["code"].type != JsonVal::Int || verJson["code"].i != 0) {
			if (verJson["code"].i == -101) code = -101;
			outErr = "解析直播姬版本号失败";
			return false;
		}
		std::string candidate = (verJson["data"]["build"].type == JsonVal::String)
			? verJson["data"]["build"].s
			: std::to_string(verJson["data"]["build"].i);
		if (candidate.empty() || candidate == "0" || candidate.find_first_not_of("0123456789") != std::string::npos) {
			outErr = "直播姬版本号无效";
			return false;
		}
		buildStr = std::move(candidate);
		expires = GetTickCount64() + 6ULL * 60 * 60 * 1000;
	}

	params["ts"] = std::to_string((int64_t)time(nullptr));
	params["platform"] = "pc_link";
	params["build"] = buildStr;
	params["appkey"] = APP_KEY;
	params["csrf"] = creds.bili_jct;
	params["csrf_token"] = creds.bili_jct;

	// std::map iterates in ascending ASCII key order (matches URLSearchParams.sort())
	std::string query;
	for (const auto &kv : params) {
		if (!query.empty()) query.push_back('&');
		query += UrlEncode(kv.first) + "=" + UrlEncode(kv.second);
	}

	std::string sign = Md5Hex(query + APP_SECRET);
	outBody = query + "&sign=" + sign;
	return true;
}

} // namespace

// ============================================================================
// BiliApi public methods
// ============================================================================

void BiliApi::BeginShutdown() {
	shuttingDown = true;
}

void BiliApi::CloseSession() {
	if (session) WinHttpCloseHandle(session);
	session = nullptr;
}

std::string BiliApi::GetConfigPath() {
	wchar_t appData[MAX_PATH] = {0};
	if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
		std::wstring dir = std::wstring(appData) + L"\\obs-studio\\plugin_config\\obs-bili-live";
		CreateDirectoryW((std::wstring(appData) + L"\\obs-studio").c_str(), nullptr);
		CreateDirectoryW((std::wstring(appData) + L"\\obs-studio\\plugin_config").c_str(), nullptr);
		CreateDirectoryW(dir.c_str(), nullptr);
		return WideToUtf8(dir + L"\\config.ini");
	}
	return {};
}

bool BiliApi::LoadCredentials(BiliCredentials &out) {
	out = {};
	auto path = Utf8ToWide(GetConfigPath());
	FILE *f = _wfopen(path.c_str(), L"rb");
	if (!f) return false;
	std::string data(65536, '\0');
	size_t n = fread(data.data(), 1, data.size(), f);
	bool complete = feof(f) && !ferror(f);
	fclose(f);
	if (!complete || !n) return false;
	data.resize(n);

	bool legacy = data.compare(0, 9, "SESSDATA=") == 0;
	if (!legacy) {
		DATA_BLOB input{(DWORD)n, (BYTE *)data.data()}, plain{};
		if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
			CRYPTPROTECT_UI_FORBIDDEN, &plain)) return false;
		data.assign((char *)plain.pbData, plain.cbData);
		SecureZeroMemory(plain.pbData, plain.cbData);
		LocalFree(plain.pbData);
	}

	BiliCredentials creds;
	bool start = false, stop = false;
	std::istringstream lines(data);
	std::string line;
	while (std::getline(lines, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		size_t eq = line.find('=');
		if (eq == std::string::npos) continue;
		auto k = line.substr(0, eq), v = line.substr(eq + 1);
		if (k == "SESSDATA") creds.sessdata = v;
		else if (k == "bili_jct") creds.bili_jct = v;
		else if (k == "DedeUserID") creds.dede_userid = v;
		// Old builds wrote auto_start_obs_stream=1 without asking the user.
		else if (k == "linked_start") start = (v == "1");
		else if (k == "linked_stop") stop = (v == "1");
	}
	if (!creds.IsValid()) return false;
	// Never opt users into an action they previously disabled.
	creds.linked = start && stop;
	if (legacy && !SaveCredentials(creds)) {
		MessageBoxW(nullptr, L"旧版明文凭证未能加密，请检查配置文件权限。", L"B站直播", MB_ICONWARNING);
		return false;
	}
	out = std::move(creds);
	return true;
}

bool BiliApi::SaveCredentials(const BiliCredentials &creds) {
	auto path = Utf8ToWide(GetConfigPath());
	if (path.empty() || !creds.IsValid()) return false;
	std::string data = "SESSDATA=" + creds.sessdata + "\nbili_jct=" + creds.bili_jct +
		"\nDedeUserID=" + creds.dede_userid + "\nlinked_start=" +
		(creds.linked ? "1" : "0") + "\nlinked_stop=" +
		(creds.linked ? "1\n" : "0\n");
	DATA_BLOB input{(DWORD)data.size(), (BYTE *)data.data()}, encrypted{};
	if (!CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr,
		CRYPTPROTECT_UI_FORBIDDEN, &encrypted)) return false;

	// Replace only after a complete write so migration preserves the original on failure.
	auto temp = path + L".tmp";
	FILE *f = _wfopen(temp.c_str(), L"wb");
	bool ok = f && fwrite(encrypted.pbData, 1, encrypted.cbData, f) == encrypted.cbData;
	LocalFree(encrypted.pbData);
	if (!f) return false;
	if (fclose(f) != 0) ok = false;
	if (ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		return true;
	DeleteFileW(temp.c_str());
	return false;
}

bool BiliApi::ClearCredentials() {
	auto path = Utf8ToWide(GetConfigPath());
	return !path.empty() && (DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND);
}

BiliQrLoginSession BiliApi::GenerateLoginQr() {
	BiliQrLoginSession res;
	HttpResponse http = HttpRequest(
		L"GET",
		L"passport.bilibili.com",
		L"/x/passport-login/web/qrcode/generate",
		"");
	if (!http.ok) {
		res.error = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].i != 0) {
		res.error = "生成登录二维码失败";
		return res;
	}
	res.url = j["data"]["url"].s;
	res.qrcode_key = j["data"]["qrcode_key"].s;
	res.ok = !res.url.empty() && !res.qrcode_key.empty();
	return res;
}

BiliQrPollResult BiliApi::PollLoginQr(const std::string &qrcode_key) {
	BiliQrPollResult res;
	std::wstring path = L"/x/passport-login/web/qrcode/poll?qrcode_key=" + Utf8ToWide(UrlEncode(qrcode_key));
	HttpResponse http = HttpRequest(L"GET", L"passport.bilibili.com", path, "", "", L"", true);
	if (!http.ok) {
		res.message = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].i != 0) {
		res.message = "轮询二维码状态失败";
		return res;
	}
	res.code = (int)j["data"]["code"].i;
	res.message = j["data"]["message"].s;

	if (res.code == 0) {
		std::string redirectUrl = j["data"]["url"].s;
		res.creds.sessdata = ExtractCookieValue(http.set_cookies, "SESSDATA");
		res.creds.bili_jct = ExtractCookieValue(http.set_cookies, "bili_jct");
		res.creds.dede_userid = ExtractCookieValue(http.set_cookies, "DedeUserID");
		if (res.creds.sessdata.empty()) res.creds.sessdata = ExtractQueryParam(redirectUrl, "SESSDATA");
		if (res.creds.bili_jct.empty()) res.creds.bili_jct = ExtractQueryParam(redirectUrl, "bili_jct");
		if (res.creds.dede_userid.empty()) res.creds.dede_userid = ExtractQueryParam(redirectUrl, "DedeUserID");
	}
	return res;
}

BiliRoomInfo BiliApi::GetRoomInfo(const BiliCredentials &creds) {
	BiliRoomInfo res;
	HttpResponse http = HttpRequest(
		L"GET",
		L"api.live.bilibili.com",
		L"/xlive/app-blink/v1/room/GetInfo?platform=pc",
		creds.ToCookieHeader());
	if (!http.ok) {
		if (http.status == 401) res.code = -101;
		res.error = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].type != JsonVal::Int) {
		res.error = "解析直播间信息失败";
		return res;
	}
	res.code = (int)j["code"].i;
	if (res.code != 0) {
		res.error = !j["message"].s.empty() ? j["message"].s : ("错误码: " + std::to_string(j["code"].i));
		return res;
	}
	const auto &d = j["data"];
	res.room_id = d["room_id"].i;
	res.area_v2_id = d["area_v2_id"].i;
	const auto &status = d["live_status"];
	if (status.type == JsonVal::Int && status.i >= 0 && status.i <= 2) {
		res.live_status = (int)status.i;
	} else if (status.type == JsonVal::String && status.s.size() == 1 &&
	           status.s[0] >= '0' && status.s[0] <= '2') {
		res.live_status = status.s[0] - '0';
	} else {
		res.error = "直播状态不可用";
		return res;
	}
	res.title = d["title"].s;
	res.area_v2_name = d["area_v2_name"].s;
	res.area_v2_parent_name = d["area_v2_parent_name"].s;
	res.ok = (res.room_id > 0);
	if (!res.ok) res.error = "未获取到直播间号，请确认账号已开通 B 站直播间";
	return res;
}

BiliSimpleResult BiliApi::UpdateRoomTitle(const BiliCredentials &creds, int64_t room_id, const std::string &title) {
	BiliSimpleResult res;
	std::string body = "room_id=" + std::to_string(room_id) +
	                   "&title=" + UrlEncode(title) +
	                   "&csrf=" + UrlEncode(creds.bili_jct) +
	                   "&csrf_token=" + UrlEncode(creds.bili_jct);
	HttpResponse http = HttpRequest(
		L"POST",
		L"api.live.bilibili.com",
		L"/room/v1/Room/update",
		creds.ToCookieHeader(),
		body,
		L"application/x-www-form-urlencoded; charset=UTF-8");
	if (!http.ok) {
		if (http.status == 401) res.code = -101;
		res.error = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].type != JsonVal::Int) {
		res.error = "解析响应失败";
		return res;
	}
	res.code = (int)j["code"].i;
	res.ok = (res.code == 0);
	if (!res.ok) res.error = !j["message"].s.empty() ? j["message"].s : j["msg"].s;
	return res;
}

static int64_t JsonToInt64(const JsonVal &v) {
	if (v.type == JsonVal::Int) return v.i;
	if (v.type == JsonVal::String && !v.s.empty()) return strtoll(v.s.c_str(), nullptr, 10);
	return 0;
}

BiliAreaListResult BiliApi::GetAreaList() {
	BiliAreaListResult res;
	HttpResponse http = HttpRequest(L"GET", L"api.live.bilibili.com", L"/room/v1/Area/getList", "");
	if (!http.ok) {
		res.error = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].i != 0 || j["data"].type != JsonVal::Array) {
		res.error = "解析分区列表失败";
		return res;
	}
	for (const auto &p : j["data"].arr) {
		BiliParentArea parent;
		parent.id = JsonToInt64(p["id"]);
		parent.name = p["name"].s;
		const auto &list = p["list"];
		if (list.type == JsonVal::Array) {
			for (const auto &c : list.arr) {
				BiliSubArea sub;
				sub.id = JsonToInt64(c["id"]);
				sub.name = c["name"].s;
				sub.parent_id = parent.id;
				sub.parent_name = parent.name;
				if (sub.id > 0 && !sub.name.empty()) {
					parent.children.push_back(std::move(sub));
				}
			}
		}
		if (!parent.name.empty() && !parent.children.empty()) {
			res.parents.push_back(std::move(parent));
		}
	}
	res.ok = !res.parents.empty();
	if (!res.ok) res.error = "未获取到有效分区数据";
	return res;
}

BiliSimpleResult BiliApi::UpdateRoomArea(const BiliCredentials &creds, int64_t room_id, int64_t area_id) {
	BiliSimpleResult res;
	std::string body = "room_id=" + std::to_string(room_id) +
	                   "&area_id=" + std::to_string(area_id) +
	                   "&csrf=" + UrlEncode(creds.bili_jct) +
	                   "&csrf_token=" + UrlEncode(creds.bili_jct);
	HttpResponse http = HttpRequest(
		L"POST",
		L"api.live.bilibili.com",
		L"/room/v1/Room/update",
		creds.ToCookieHeader(),
		body,
		L"application/x-www-form-urlencoded; charset=UTF-8");
	if (!http.ok) {
		if (http.status == 401) res.code = -101;
		res.error = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].type != JsonVal::Int) {
		res.error = "解析响应失败";
		return res;
	}
	res.code = (int)j["code"].i;
	res.ok = (res.code == 0);
	if (!res.ok) res.error = !j["message"].s.empty() ? j["message"].s : j["msg"].s;
	return res;
}

BiliStartLiveResult BiliApi::StartLive(const BiliCredentials &creds, int64_t room_id, int64_t area_v2) {
	BiliStartLiveResult res;
	std::string signedBody;
	std::string err;
	if (!BuildSignedBody(creds, {
			{"room_id", std::to_string(room_id)},
			{"area_v2", std::to_string(area_v2)},
		}, signedBody, err, res.code)) {
		res.error = err;
		return res;
	}

	HttpResponse http = HttpRequest(
		L"POST",
		L"api.live.bilibili.com",
		L"/room/v1/Room/startLive",
		creds.ToCookieHeader(),
		signedBody,
		L"application/x-www-form-urlencoded; charset=UTF-8");
	if (!http.ok) {
		if (http.status == 401) res.code = -101;
		res.error = http.error;
		return res;
	}

	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].type != JsonVal::Int) {
		res.error = "解析开播响应失败";
		return res;
	}

	res.code = (int)j["code"].i;
	if (res.code == 0) {
		res.ok = true;
		res.rtmp_addr = j["data"]["rtmp"]["addr"].s;
		res.rtmp_code = j["data"]["rtmp"]["code"].s;
		return res;
	}

	// Face auth required (code 60024 or need_face_auth == true)
	if (res.code == 60024 || j["data"]["need_face_auth"].b) {
		res.need_face_auth = true;
		res.face_auth_qr = j["data"]["qr"].s;
		res.error = "需要手机 B 站 APP 扫码完成人脸识别后再次开播";
		return res;
	}

	// Risk control voucher check
	if (http.body.find("voucher_") != std::string::npos) {
		res.need_voucher = true;
		res.error = "触发 B 站风控验证，请在浏览器打开开播页面手动完成验证后再试";
		return res;
	}

	res.error = !j["message"].s.empty() ? j["message"].s : (!j["msg"].s.empty() ? j["msg"].s : http.body);
	return res;
}

BiliSimpleResult BiliApi::StopLive(const BiliCredentials &creds, int64_t room_id) {
	BiliSimpleResult res;
	std::string signedBody;
	std::string err;
	if (!BuildSignedBody(creds, {
			{"room_id", std::to_string(room_id)},
		}, signedBody, err, res.code)) {
		res.error = err;
		return res;
	}

	HttpResponse http = HttpRequest(
		L"POST",
		L"api.live.bilibili.com",
		L"/room/v1/Room/stopLive",
		creds.ToCookieHeader(),
		signedBody,
		L"application/x-www-form-urlencoded; charset=UTF-8");
	if (!http.ok) {
		if (http.status == 401) res.code = -101;
		res.error = http.error;
		return res;
	}
	JsonVal j;
	if (!ParseJson(http.body, j) || j["code"].type != JsonVal::Int) {
		res.error = "解析停播响应失败";
		return res;
	}
	res.code = (int)j["code"].i;
	res.ok = (res.code == 0);
	if (!res.ok) res.error = !j["message"].s.empty() ? j["message"].s : j["msg"].s;
	return res;
}
