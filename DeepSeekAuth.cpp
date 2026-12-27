#include <winsock2.h>
#include <ws2tcpip.h>
#include "DeepSeekAuth.h"
#include "DeepSeekApi.h"

#include <bcrypt.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace dsauth {

namespace {

const wchar_t* kPlatformHost = L"platform.deepseek.com";
const wchar_t* kClientVersion = L"0.3.0-rc.4";

std::string WideToUtf8(const std::wstring& text)
{
    if (text.empty())
        return std::string();
    int len = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return std::string();
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], len, nullptr, nullptr);
    return out;
}

std::string JsonEscape(const std::string& in)
{
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                sprintf_s(buf, "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            }
            else
            {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

bool RandomBytes(unsigned char* out, size_t len)
{
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

bool Sha256(const std::string& data, unsigned char out[32])
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    do
    {
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
            break;
        if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) != 0)
            break;
        if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
            static_cast<ULONG>(data.size()), 0) != 0)
            break;
        if (BCryptFinishHash(hash, out, 32, 0) != 0)
            break;
        ok = true;
    } while (false);
    if (hash != nullptr)
        BCryptDestroyHash(hash);
    if (alg != nullptr)
        BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

std::string Base64UrlEncode(const unsigned char* data, size_t len)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((len + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < len)
    {
        const uint32_t n = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out.push_back(tbl[(n >> 18) & 63]);
        out.push_back(tbl[(n >> 12) & 63]);
        out.push_back(tbl[(n >> 6) & 63]);
        out.push_back(tbl[n & 63]);
        i += 3;
    }
    if (len - i == 1)
    {
        const uint32_t n = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(tbl[(n >> 18) & 63]);
        out.push_back(tbl[(n >> 12) & 63]);
    }
    else if (len - i == 2)
    {
        const uint32_t n = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8);
        out.push_back(tbl[(n >> 18) & 63]);
        out.push_back(tbl[(n >> 12) & 63]);
        out.push_back(tbl[(n >> 6) & 63]);
    }
    return out;
}

std::string MakeRandomToken()
{
    unsigned char bytes[32];
    if (!RandomBytes(bytes, sizeof(bytes)))
    {
        // Very unlikely fallback; still yields unpredictable-enough identifiers.
        const ULONGLONG seed = GetTickCount64() ^ (static_cast<ULONGLONG>(GetCurrentProcessId()) << 32);
        for (size_t i = 0; i < sizeof(bytes); ++i)
            bytes[i] = static_cast<unsigned char>((seed >> ((i % 8) * 8)) ^ (i * 31 + 7));
    }
    return Base64UrlEncode(bytes, sizeof(bytes));
}

int HexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::string UrlDecode(const std::string& in)
{
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i)
    {
        const char c = in[i];
        if (c == '+')
        {
            out.push_back(' ');
        }
        else if (c == '%' && i + 2 < in.size())
        {
            const int hi = HexValue(in[i + 1]);
            const int lo = HexValue(in[i + 2]);
            if (hi >= 0 && lo >= 0)
            {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(c);
        }
        else
        {
            out.push_back(c);
        }
    }
    return out;
}

void CollectQueryParam(const std::string& query, const char* key, std::string& value, int& count)
{
    const std::string needle(key);
    size_t pos = 0;
    while (pos <= query.size())
    {
        size_t amp = query.find('&', pos);
        if (amp == std::string::npos)
            amp = query.size();
        const std::string pair = query.substr(pos, amp - pos);
        const size_t eq = pair.find('=');
        const std::string name = eq == std::string::npos ? pair : pair.substr(0, eq);
        if (UrlDecode(name) == needle)
        {
            ++count;
            value = eq == std::string::npos ? std::string() : UrlDecode(pair.substr(eq + 1));
        }
        pos = amp + 1;
    }
}

bool IsAllowedAuthorizeUrl(const std::wstring& url)
{
    static const std::wstring prefix = L"https://platform.deepseek.com/dsh/authorize";
    if (url.compare(0, prefix.size(), prefix) != 0)
        return false;
    if (url.size() == prefix.size())
        return true;
    return url[prefix.size()] == L'?';
}

class CallbackServer
{
public:
    ~CallbackServer() { Close(); }

    bool Start(std::wstring& error)
    {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        {
            error = L"无法初始化本地网络（WSAStartup 失败）";
            return false;
        }
        wsa_started_ = true;

        listen_sock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_sock_ == INVALID_SOCKET)
        {
            error = L"无法创建本地回调端口";
            return false;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(listen_sock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
        {
            error = L"无法绑定本地回调端口";
            return false;
        }
        int len = sizeof(addr);
        if (getsockname(listen_sock_, reinterpret_cast<sockaddr*>(&addr), &len) != 0)
        {
            error = L"无法获取本地回调端口";
            return false;
        }
        port_ = ntohs(addr.sin_port);
        if (listen(listen_sock_, 4) != 0)
        {
            error = L"无法监听本地回调端口";
            return false;
        }
        return true;
    }

    int port() const { return port_; }

    void set_expected_state(const std::string& state) { expected_state_ = state; }

    enum class WaitResult { Ok, Timeout, Cancelled, Error };

    WaitResult WaitForCode(HANDLE cancel_event, DWORD timeout_ms, std::string& code_out, std::wstring& error_out)
    {
        static const char* kSuccessHtml =
            "<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\"><title>DeepSeek 登录成功</title></head>"
            "<body style=\"font-family:'Microsoft YaHei UI',sans-serif;text-align:center;padding-top:80px;color:#222\">"
            "<h2>登录成功</h2><p>已获得 DeepSeek 账号授权。</p>"
            "<p>可以关闭此页面并返回 TrafficMonitor。</p>"
            "<script>setTimeout(function(){window.close();},800);</script></body></html>";
        static const char* kBadStateHtml =
            "<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\"><title>DeepSeek 授权校验失败</title></head>"
            "<body style=\"font-family:'Microsoft YaHei UI',sans-serif;text-align:center;padding-top:80px;color:#222\">"
            "<h2>授权校验失败</h2><p>请关闭此页面，回到 TrafficMonitor 重新点击登录。</p></body></html>";

        const ULONGLONG deadline = GetTickCount64() + timeout_ms;
        for (;;)
        {
            if (cancel_event != nullptr && WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0)
            {
                error_out = L"已取消";
                return WaitResult::Cancelled;
            }
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline)
            {
                error_out = L"等待浏览器授权超时，请重试";
                return WaitResult::Timeout;
            }

            const DWORD remain = static_cast<DWORD>(std::min<ULONGLONG>(deadline - now, 0x7FFFFFFF));
            const DWORD slice = std::min<DWORD>(remain, 200);
            fd_set readfds;
            FD_ZERO(&readfds);
            FD_SET(listen_sock_, &readfds);
            timeval tv{};
            tv.tv_sec = static_cast<long>(slice / 1000);
            tv.tv_usec = static_cast<long>((slice % 1000) * 1000);
            const int sel = select(0, &readfds, nullptr, nullptr, &tv);
            if (sel == SOCKET_ERROR)
            {
                error_out = L"本地回调端口异常";
                return WaitResult::Error;
            }
            if (sel == 0)
                continue;

            SOCKET client = accept(listen_sock_, nullptr, nullptr);
            if (client == INVALID_SOCKET)
                continue;

            std::string request;
            char buf[2048];
            while (request.size() < 16384)
            {
                const int n = recv(client, buf, sizeof(buf), 0);
                if (n <= 0)
                    break;
                request.append(buf, static_cast<size_t>(n));
                if (request.find("\r\n\r\n") != std::string::npos)
                    break;
            }

            const size_t line_end = request.find("\r\n");
            const std::string line = request.substr(0, line_end == std::string::npos ? request.size() : line_end);
            const size_t sp1 = line.find(' ');
            const size_t sp2 = sp1 == std::string::npos ? std::string::npos : line.find(' ', sp1 + 1);
            const std::string method = sp1 == std::string::npos ? std::string() : line.substr(0, sp1);
            const std::string target = (sp1 == std::string::npos || sp2 == std::string::npos)
                ? std::string() : line.substr(sp1 + 1, sp2 - sp1 - 1);
            const size_t qpos = target.find('?');
            const std::string path = qpos == std::string::npos ? target : target.substr(0, qpos);
            const std::string query = qpos == std::string::npos ? std::string() : target.substr(qpos + 1);

            if (path == "/favicon.ico" || method != "GET" || path != "/oauth/callback")
            {
                SendResponse(client, 404, "Not Found", "");
                closesocket(client);
                continue;
            }

            std::string code;
            std::string state;
            int code_count = 0;
            int state_count = 0;
            CollectQueryParam(query, "code", code, code_count);
            CollectQueryParam(query, "state", state, state_count);

            if (state_count != 1 || code_count != 1 || state != expected_state_ || code.empty())
            {
                SendResponse(client, 400, "Bad Request", kBadStateHtml);
                closesocket(client);
                error_out = L"浏览器回调校验失败（state 不匹配）";
                return WaitResult::Error;
            }

            SendResponse(client, 200, "OK", kSuccessHtml);
            closesocket(client);
            code_out = code;
            return WaitResult::Ok;
        }
    }

    void Close()
    {
        if (listen_sock_ != INVALID_SOCKET)
        {
            closesocket(listen_sock_);
            listen_sock_ = INVALID_SOCKET;
        }
        if (wsa_started_)
        {
            WSACleanup();
            wsa_started_ = false;
        }
    }

private:
    static void SendResponse(SOCKET client, int status, const char* reason, const char* html)
    {
        const std::string body = html != nullptr ? html : "";
        std::string response = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
        response += "Content-Type: text/html; charset=utf-8\r\n";
        response += "Cache-Control: no-store\r\n";
        response += "Connection: close\r\n";
        response += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        response += body;
        size_t sent = 0;
        while (sent < response.size())
        {
            const int n = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
            if (n <= 0)
                break;
            sent += static_cast<size_t>(n);
        }
    }

    SOCKET listen_sock_ = INVALID_SOCKET;
    bool wsa_started_ = false;
    int port_ = 0;
    std::string expected_state_;
};

std::wstring GetOsVersionString()
{
    typedef LONG(WINAPI* RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll != nullptr)
    {
        auto fn = reinterpret_cast<RtlGetVersionPtr>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn != nullptr)
        {
            RTL_OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0)
            {
                wchar_t buf[64];
                swprintf_s(buf, L"Windows %lu.%lu.%lu", info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber);
                return buf;
            }
        }
    }
    return L"Windows";
}

std::wstring FormatError(const wchar_t* what, unsigned long code)
{
    wchar_t buf[160];
    swprintf_s(buf, L"%s（错误码 %lu）", what, code);
    return buf;
}

void CancelAuth(const std::wstring& authorize_id, const std::string& verifier, int tz)
{
    const std::string body = "{\"authorize_id\":\"" + JsonEscape(WideToUtf8(authorize_id)) +
        "\",\"code_verifier\":\"" + verifier + "\"}";
    dsapi::HttpRequest(L"POST", kPlatformHost, L"/auth-api/v0/dsh/auth_cancel",
        BuildClientHeaders(tz, true), body);
}

} // namespace

std::wstring BuildClientHeaders(int tz_offset_seconds, bool json_body)
{
    wchar_t tz_buf[16];
    swprintf_s(tz_buf, L"%d", tz_offset_seconds);
    std::wstring headers;
    headers += L"Accept: application/json, text/plain, */*\r\n";
    headers += L"Referer: https://platform.deepseek.com/\r\n";
    headers += L"Origin: https://platform.deepseek.com\r\n";
    headers += L"x-client-bundle-id: \r\n";
    headers += L"x-client-platform: desktop-win\r\n";
    headers += L"x-client-version: ";
    headers += kClientVersion;
    headers += L"\r\n";
    headers += L"x-client-locale: zh_CN\r\n";
    headers += L"x-client-timezone-offset: ";
    headers += tz_buf;
    headers += L"\r\n";
    if (json_body)
        headers += L"Content-Type: application/json\r\n";
    return headers;
}

std::wstring GenerateDeviceId()
{
    unsigned char b[16] = {};
    if (!RandomBytes(b, sizeof(b)))
    {
        const ULONGLONG seed = GetTickCount64() ^ (static_cast<ULONGLONG>(GetCurrentProcessId()) << 40);
        for (size_t i = 0; i < sizeof(b); ++i)
            b[i] = static_cast<unsigned char>((seed >> ((i % 8) * 8)) ^ (i * 17 + 3));
    }
    b[6] = static_cast<unsigned char>((b[6] & 0x0F) | 0x40);
    b[8] = static_cast<unsigned char>((b[8] & 0x3F) | 0x80);
    wchar_t buf[40];
    swprintf_s(buf, L"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return buf;
}

OAuthLoginResult LoginDeepSeekAccount(HANDLE cancel_event, const std::wstring& device_id, int tz_offset_seconds)
{
    OAuthLoginResult result;
    result.device_id = device_id.empty() ? GenerateDeviceId() : device_id;

    const std::string verifier = MakeRandomToken();
    const std::string state = MakeRandomToken();
    unsigned char digest[32];
    if (!Sha256(verifier, digest))
    {
        result.error = L"生成 PKCE 校验失败";
        return result;
    }
    const std::string challenge = Base64UrlEncode(digest, 32);

    CallbackServer server;
    if (!server.Start(result.error))
        return result;
    server.set_expected_state(state);

    const std::wstring redirect_uri_wide = L"http://127.0.0.1:" + std::to_wstring(server.port()) + L"/oauth/callback";
    const std::string redirect_uri = WideToUtf8(redirect_uri_wide);

    // 1) auth_init
    std::string init_body = "{";
    init_body += "\"code_challenge\":\"" + challenge + "\",";
    init_body += "\"code_challenge_method\":\"S256\",";
    init_body += "\"state\":\"" + state + "\",";
    init_body += "\"redirect_uri\":\"" + JsonEscape(redirect_uri) + "\",";
    init_body += "\"locale\":\"zh_CN\",";
    init_body += "\"login_source\":\"web\"}";

    const std::wstring headers = BuildClientHeaders(tz_offset_seconds, true);
    const dsapi::HttpResponse init_resp = dsapi::HttpRequest(L"POST", kPlatformHost,
        L"/auth-api/v0/dsh/auth_init", headers, init_body);
    if (!init_resp.transport_ok)
    {
        result.error = FormatError(L"连接 DeepSeek 平台失败", init_resp.win32_error);
        return result;
    }
    if (init_resp.status != 200)
    {
        wchar_t buf[64];
        swprintf_s(buf, L"auth_init 返回 HTTP %lu", init_resp.status);
        result.error = buf;
        return result;
    }
    const dsapi::ParsedAuthInit init = dsapi::ParseAuthInitResponse(init_resp.body);
    if (!init.ok)
    {
        result.error = L"auth_init：" + init.error;
        return result;
    }
    if (!IsAllowedAuthorizeUrl(init.authorize_url))
    {
        result.error = L"平台返回了意外的授权地址";
        return result;
    }

    // 2) open the authorize page in the default browser
    const HINSTANCE shell_result = ShellExecuteW(nullptr, L"open", init.authorize_url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(shell_result) <= 32)
    {
        CancelAuth(init.authorize_id, verifier, tz_offset_seconds);
        result.error = L"无法打开浏览器";
        return result;
    }

    // 3) wait for the loopback redirect
    std::string code;
    std::wstring wait_error;
    const CallbackServer::WaitResult wr = server.WaitForCode(cancel_event, 5u * 60u * 1000u, code, wait_error);
    if (wr != CallbackServer::WaitResult::Ok)
    {
        CancelAuth(init.authorize_id, verifier, tz_offset_seconds);
        result.error = wait_error;
        return result;
    }

    // 4) exchange the authorization code for the account token
    std::string exchange_body = "{";
    exchange_body += "\"code\":\"" + JsonEscape(code) + "\",";
    exchange_body += "\"code_verifier\":\"" + verifier + "\",";
    exchange_body += "\"redirect_uri\":\"" + JsonEscape(redirect_uri) + "\",";
    exchange_body += "\"device_id\":\"" + WideToUtf8(result.device_id) + "\",";
    exchange_body += "\"device_model\":\"win32-x64\",";
    exchange_body += "\"os_version\":\"" + JsonEscape(WideToUtf8(GetOsVersionString())) + "\"}";

    const dsapi::HttpResponse exchange_resp = dsapi::HttpRequest(L"POST", kPlatformHost,
        L"/auth-api/v0/dsh/auth_exchange", headers, exchange_body);
    if (!exchange_resp.transport_ok)
    {
        result.error = FormatError(L"兑换账号 Token 失败", exchange_resp.win32_error);
        return result;
    }
    if (exchange_resp.status != 200)
    {
        wchar_t buf[64];
        swprintf_s(buf, L"auth_exchange 返回 HTTP %lu", exchange_resp.status);
        result.error = buf;
        return result;
    }
    const dsapi::ParsedAuthExchange exchange = dsapi::ParseAuthExchangeResponse(exchange_resp.body);
    if (!exchange.ok)
    {
        result.error = L"auth_exchange：" + exchange.error;
        return result;
    }

    result.ok = true;
    result.account_token = exchange.token;
    result.user_name = exchange.user_name;
    return result;
}

} // namespace dsauth
