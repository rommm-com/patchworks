#include "ListServer.h"

#include <windows.h>
#include <winhttp.h>
#include <iterator>
#include <memory>
#include "WinKit.h"

namespace smas {
namespace patcher {

namespace {

constexpr int kMillisecondsWithoutAnswer = 15000;
constexpr size_t kPartBytes = 64 * 1024;
constexpr size_t kLongestHost = 256;

struct Closer {
    void operator()(void* handle) const { WinHttpCloseHandle(handle); }
};
using Handle = std::unique_ptr<void, Closer>;

} // namespace

ListServer::ListServer() {
    session_ = WinHttpOpen(L"Patchworks", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session_ != nullptr) WinHttpSetTimeouts(session_, kMillisecondsWithoutAnswer, kMillisecondsWithoutAnswer, kMillisecondsWithoutAnswer, kMillisecondsWithoutAnswer);
}

ListServer::~ListServer() {
    if (session_ != nullptr) WinHttpCloseHandle(session_);
}

int ListServer::get(const std::string& address, uint64_t most, std::vector<uint8_t>& bytes) {
    bytes.clear();
    const std::wstring url = wide(address);
    wchar_t host[kLongestHost] = {};
    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof(parts);
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.dwUrlPathLength = static_cast<DWORD>(-1);        // path and query then point into `url`, one behind the other
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (session_ == nullptr || !WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return 0;
    const std::wstring object(parts.lpszUrlPath, parts.dwUrlPathLength + parts.dwExtraInfoLength);
    const Handle connection(WinHttpConnect(session_, host, parts.nPort, 0));
    if (connection == nullptr) return 0;
    const DWORD flags = WINHTTP_FLAG_REFRESH | (parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    const Handle request(WinHttpOpenRequest(connection.get(), L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (request == nullptr || !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request.get(), nullptr)) return 0;
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) return 0;
    std::vector<uint8_t> part(kPartBytes);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request.get(), part.data(), static_cast<DWORD>(part.size()), &got)) {
            bytes.clear();
            return 0;
        }
        if (got == 0) break;
        if (got > most - bytes.size()) {
            bytes.clear();
            break;
        }
        bytes.insert(bytes.end(), part.begin(), part.begin() + got);
    }
    return static_cast<int>(status);
}

} // namespace patcher
} // namespace smas
