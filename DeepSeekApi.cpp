#include "DeepSeekApi.h"
#include "MiniJson.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <cstdio>
#include <cwchar>
#include <mutex>

namespace dsapi {

std::wstring Utf8ToWide(const std::string& text)
{
    if (text.empty())
        return std::wstring();
    int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (len <= 0)
        return std::wstring();
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], len);
    return out;
}

bool ParseDecimal(const std::string& text, double& out)
{
    size_t i = 0;
    const size_t n = text.size();
    while (i < n && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
        ++i;
    if (i >= n)
        return false;

    bool neg = false;
    if (text[i] == '+' || text[i] == '-')
    {
        neg = text[i] == '-';
        ++i;
    }
    if (i >= n || text[i] < '0' || text[i] > '9')
        return false;

    double value = 0.0;
    bool any = false;
    while (i < n && text[i] >= '0' && text[i] <= '9')
    {
        value = value * 10.0 + (text[i] - '0');
        any = true;
        ++i;
    }
    if (i < n && text[i] == '.')
    {
        ++i;
        double scale = 0.1;
        while (i < n && text[i] >= '0' && text[i] <= '9')
        {
            value += (text[i] - '0') * scale;
            scale *= 0.1;
            any = true;
            ++i;
        }
    }
    if (!any)
        return false;
    if (i < n && (text[i] == 'e' || text[i] == 'E'))
    {
        ++i;
        bool exp_neg = false;
        if (i < n && (text[i] == '+' || text[i] == '-'))
        {
            exp_neg = text[i] == '-';
            ++i;
        }
        if (i >= n || text[i] < '0' || text[i] > '9')
            return false;
        int exp = 0;
        while (i < n && text[i] >= '0' && text[i] <= '9')
        {
            if (exp < 1000)
                exp = exp * 10 + (text[i] - '0');
            ++i;
        }
        double factor = 1.0;
        for (int k = 0; k < exp; ++k)
            factor *= 10.0;
        value = exp_neg ? value / factor : value * factor;
    }
    while (i < n && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
        ++i;
    if (i != n)
        return false;
    out = neg ? -value : value;
    return true;
}

namespace {

bool ValueToDouble(const minijson::Value* v, double& out)
{
    if (v == nullptr)
        return false;
    if (v->type == minijson::Value::Type::Number)
    {
        out = v->number;
        return true;
    }
    if (v->type == minijson::Value::Type::String)
        return ParseDecimal(v->string, out);
    return false;
}

bool ValueToInt64(const minijson::Value* v, int64_t& out)
{
    double d = 0;
    if (!ValueToDouble(v, d))
        return false;
    out = static_cast<int64_t>(d);
    return true;
}

std::wstring MakeError(const minijson::Value* code, const minijson::Value* msg, const wchar_t* fallback)
{
    std::wstring text;
    double code_num = 0;
    bool has_code = ValueToDouble(code, code_num);
    if (has_code && code_num == 40002)
        return L"未登录或登录已失效（40002），请重新获取网页登录的 userToken";
    if (has_code && code_num == 40003)
        return L"Token 无效或已过期（40003），请重新获取网页登录的 userToken（通常以 eyJ 开头，不是 sk- 开头的 API Key）";
    if (!has_code)
        text = fallback;
    else
    {
        wchar_t buf[64];
        swprintf_s(buf, L"接口返回错误 code=%.0f", code_num);
        text = buf;
        if (msg != nullptr && msg->IsString() && !msg->string.empty())
            text += L"：" + Utf8ToWide(msg->string);
        return text;
    }
    if (msg != nullptr && msg->IsString() && !msg->string.empty())
        text += L"（" + Utf8ToWide(msg->string) + L"）";
    return text;
}

std::wstring UpperCurrency(const std::string& s)
{
    std::wstring w = Utf8ToWide(s);
    for (auto& c : w)
    {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    return w;
}

// Common business-error handling for the platform envelope:
// {"code":0,"msg":"","data":{"biz_code":0,"biz_msg":"","biz_data":...}}
bool ExtractBizData(const minijson::Value& root, const minijson::Value*& biz, std::wstring& error)
{
    const minijson::Value* root_code = root.Find("code");
    double code_num = 0;
    if (root_code != nullptr && ValueToDouble(root_code, code_num) && code_num != 0)
    {
        error = MakeError(root_code, root.Find("msg"), L"接口返回错误");
        return false;
    }

    const minijson::Value* data = root.Find("data");
    if (data != nullptr && data->IsObject())
    {
        const minijson::Value* biz_code = data->Find("biz_code");
        double biz_code_num = 0;
        if (biz_code != nullptr && ValueToDouble(biz_code, biz_code_num) && biz_code_num != 0)
        {
            error = MakeError(biz_code, data->Find("biz_msg"), L"接口返回错误");
            return false;
        }
        biz = data->Find("biz_data");
    }
    return true;
}

} // namespace

ParsedCost ParseCostResponse(const std::string& body, const std::wstring& preferred_currency)
{
    ParsedCost result;

    minijson::Value root;
    if (!minijson::Parse(body, root) || !root.IsObject())
    {
        result.error = L"接口返回的内容不是有效的 JSON";
        return result;
    }

    // Business errors are returned with HTTP 200: {"code":40002,"msg":"Missing Token",...}
    const minijson::Value* biz = nullptr;
    if (!ExtractBizData(root, biz, result.error))
        return result;

    std::vector<const minijson::Value*> blocks;
    if (biz != nullptr)
    {
        if (biz->IsArray())
        {
            for (const auto& item : biz->array)
            {
                if (item.IsObject())
                    blocks.push_back(&item);
            }
        }
        else if (biz->IsObject())
        {
            const minijson::Value* inner = biz->Find("data");
            if (inner != nullptr && inner->IsArray())
            {
                for (const auto& item : inner->array)
                {
                    if (item.IsObject())
                        blocks.push_back(&item);
                }
            }
            else
            {
                blocks.push_back(biz);
            }
        }
    }

    if (blocks.empty())
    {
        result.ok = true;
        result.currency = preferred_currency.empty() ? L"CNY" : preferred_currency;
        return result;
    }

    const minijson::Value* chosen = nullptr;
    for (const auto* block : blocks)
    {
        const minijson::Value* cur = block->Find("currency");
        if (cur != nullptr && cur->IsString() && !preferred_currency.empty() && UpperCurrency(cur->string) == preferred_currency)
        {
            chosen = block;
            break;
        }
    }
    if (chosen == nullptr)
    {
        for (const auto* block : blocks)
        {
            const minijson::Value* cur = block->Find("currency");
            if (cur != nullptr && cur->IsString() && UpperCurrency(cur->string) == L"CNY")
            {
                chosen = block;
                break;
            }
        }
    }
    if (chosen == nullptr)
    {
        for (const auto* block : blocks)
        {
            const minijson::Value* cur = block->Find("currency");
            if (cur != nullptr && cur->IsString() && UpperCurrency(cur->string) == L"USD")
            {
                chosen = block;
                break;
            }
        }
    }
    if (chosen == nullptr)
        chosen = blocks.front();

    const minijson::Value* cur = chosen->Find("currency");
    if (cur != nullptr && cur->IsString())
        result.currency = UpperCurrency(cur->string);
    else
        result.currency = preferred_currency.empty() ? L"CNY" : preferred_currency;

    const minijson::Value* series = chosen->Find("series");
    if (series == nullptr || !series->IsArray())
    {
        result.error = L"无法解析用量数据（返回格式可能已变更）";
        return result;
    }

    for (const auto& row : series->array)
    {
        if (!row.IsObject())
            continue;
        const minijson::Value* buckets = row.Find("buckets");
        if (buckets == nullptr || !buckets->IsArray())
            continue;
        for (const auto& bucket : buckets->array)
        {
            if (!bucket.IsObject())
                continue;
            int64_t time = 0;
            double cost = 0;
            if (!ValueToInt64(bucket.Find("time"), time))
                continue;
            if (!ValueToDouble(bucket.Find("cost"), cost))
                continue;
            // Tolerate millisecond timestamps.
            if (time > 100000000000LL)
                time /= 1000;
            result.buckets.emplace_back(time, cost);
        }
    }

    result.ok = true;
    return result;
}

ParsedBalance ParseSummaryResponse(const std::string& body, const std::wstring& preferred_currency)
{
    ParsedBalance result;

    minijson::Value root;
    if (!minijson::Parse(body, root) || !root.IsObject())
    {
        result.error = L"接口返回的内容不是有效的 JSON";
        return result;
    }

    const minijson::Value* biz = nullptr;
    if (!ExtractBizData(root, biz, result.error))
        return result;
    if (biz == nullptr || !biz->IsObject())
    {
        result.error = L"接口返回数据为空";
        return result;
    }

    std::map<std::wstring, double> normal;
    std::map<std::wstring, double> bonus;
    auto add_wallets = [](const minijson::Value* list, std::map<std::wstring, double>& target) {
        if (list == nullptr || !list->IsArray())
            return;
        for (const auto& wallet : list->array)
        {
            if (!wallet.IsObject())
                continue;
            double amount = 0;
            if (!ValueToDouble(wallet.Find("balance"), amount))
                continue;
            const minijson::Value* cur = wallet.Find("currency");
            std::wstring currency = (cur != nullptr && cur->IsString() && !cur->string.empty()) ? UpperCurrency(cur->string) : L"CNY";
            target[currency] += amount;
        }
    };
    add_wallets(biz->Find("normal_wallets"), normal);
    add_wallets(biz->Find("bonus_wallets"), bonus);

    auto has_currency = [&](const std::wstring& c) {
        return normal.find(c) != normal.end() || bonus.find(c) != bonus.end();
    };
    std::wstring chosen;
    if (!preferred_currency.empty() && has_currency(preferred_currency))
        chosen = preferred_currency;
    else if (has_currency(L"CNY"))
        chosen = L"CNY";
    else if (has_currency(L"USD"))
        chosen = L"USD";
    else if (!normal.empty())
        chosen = normal.begin()->first;
    else if (!bonus.empty())
        chosen = bonus.begin()->first;
    else
        chosen = preferred_currency.empty() ? L"CNY" : preferred_currency;

    result.currency = chosen;
    auto n = normal.find(chosen);
    auto b = bonus.find(chosen);
    result.balance = (n != normal.end() ? n->second : 0.0) + (b != bonus.end() ? b->second : 0.0);
    result.ok = true;
    return result;
}

double SumCostSince(const std::vector<std::pair<int64_t, double>>& buckets, int64_t from_epoch)
{
    double total = 0.0;
    for (const auto& b : buckets)
    {
        if (b.first >= from_epoch)
            total += b.second;
    }
    return total;
}

ParsedAuthInit ParseAuthInitResponse(const std::string& body)
{
    ParsedAuthInit result;
    minijson::Value root;
    if (!minijson::Parse(body, root) || !root.IsObject())
    {
        result.error = L"接口返回的内容不是有效的 JSON";
        return result;
    }
    const minijson::Value* biz = nullptr;
    if (!ExtractBizData(root, biz, result.error))
        return result;
    if (biz == nullptr || !biz->IsObject())
    {
        result.error = L"接口返回数据为空";
        return result;
    }
    const minijson::Value* url = biz->Find("authorize_url");
    const minijson::Value* id = biz->Find("authorize_id");
    if (url != nullptr && url->IsString())
        result.authorize_url = Utf8ToWide(url->string);
    if (id != nullptr && id->IsString())
        result.authorize_id = Utf8ToWide(id->string);
    double expires = 0;
    if (ValueToDouble(biz->Find("expires_in"), expires))
        result.expires_in = static_cast<long long>(expires);
    if (result.authorize_url.empty() || result.authorize_id.empty())
    {
        result.error = L"授权初始化返回格式不正确";
        return result;
    }
    result.ok = true;
    return result;
}

ParsedAuthExchange ParseAuthExchangeResponse(const std::string& body)
{
    ParsedAuthExchange result;
    minijson::Value root;
    if (!minijson::Parse(body, root) || !root.IsObject())
    {
        result.error = L"接口返回的内容不是有效的 JSON";
        return result;
    }
    const minijson::Value* biz = nullptr;
    if (!ExtractBizData(root, biz, result.error))
        return result;
    if (biz == nullptr || !biz->IsObject())
    {
        result.error = L"接口返回数据为空";
        return result;
    }
    const minijson::Value* token = biz->Find("token");
    if (token == nullptr || !token->IsString() || token->string.empty())
    {
        result.error = L"授权兑换返回格式不正确";
        return result;
    }
    result.token = Utf8ToWide(token->string);
    const minijson::Value* user = biz->Find("user");
    if (user != nullptr && user->IsObject())
    {
        const minijson::Value* id_profile = user->Find("id_profile");
        if (id_profile != nullptr && id_profile->IsObject())
        {
            const minijson::Value* name = id_profile->Find("name");
            if (name != nullptr && name->IsString())
                result.user_name = Utf8ToWide(name->string);
        }
    }
    result.ok = true;
    return result;
}

namespace {

std::mutex g_active_request_mutex;
HINTERNET g_active_request = nullptr;

void SetActiveRequest(HINTERNET request)
{
    std::lock_guard<std::mutex> lock(g_active_request_mutex);
    g_active_request = request;
}

bool ClearActiveRequest(HINTERNET request)
{
    std::lock_guard<std::mutex> lock(g_active_request_mutex);
    if (g_active_request == request)
    {
        g_active_request = nullptr;
        return true;
    }
    return false;
}

} // namespace

void CancelActiveRequests()
{
    HINTERNET request = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_active_request_mutex);
        request = g_active_request;
        g_active_request = nullptr;
    }
    if (request != nullptr)
        WinHttpCloseHandle(request);
}

HttpResponse HttpRequest(const wchar_t* method, const std::wstring& host, const std::wstring& path_and_query,
                         const std::wstring& headers, const std::string& body)
{
    HttpResponse result;

    static const wchar_t* kUserAgent =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";

    HINTERNET session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr)
        session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr)
    {
        result.win32_error = GetLastError();
        return result;
    }

    // resolve, connect, send, receive (ms)
    WinHttpSetTimeouts(session, 5000, 5000, 10000, 15000);

    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;

    do
    {
        connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (connect == nullptr)
        {
            result.win32_error = GetLastError();
            break;
        }

        request = WinHttpOpenRequest(connect, method, path_and_query.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (request == nullptr)
        {
            result.win32_error = GetLastError();
            break;
        }
        SetActiveRequest(request);

        std::wstring all_headers = headers;
        if (!body.empty())
        {
            wchar_t len_buf[32];
            swprintf_s(len_buf, L"Content-Length: %u\r\n", static_cast<unsigned>(body.size()));
            all_headers += len_buf;
            if (all_headers.find(L"Content-Type:") == std::wstring::npos && all_headers.find(L"content-type:") == std::wstring::npos)
                all_headers += L"Content-Type: application/json\r\n";
        }

        if (!WinHttpAddRequestHeaders(request, all_headers.c_str(), static_cast<DWORD>(-1),
            WINHTTP_ADDREQ_FLAG_ADD))
        {
            result.win32_error = GetLastError();
            break;
        }

        if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
            static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0))
        {
            result.win32_error = GetLastError();
            break;
        }

        if (!WinHttpReceiveResponse(request, nullptr))
        {
            result.win32_error = GetLastError();
            break;
        }

        DWORD status = 0;
        DWORD status_size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);

        std::string response_body;
        bool read_ok = true;
        for (;;)
        {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available))
            {
                read_ok = false;
                result.win32_error = GetLastError();
                break;
            }
            if (available == 0)
                break;
            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request, &chunk[0], available, &read))
            {
                read_ok = false;
                result.win32_error = GetLastError();
                break;
            }
            if (read == 0)
                break;
            response_body.append(chunk.data(), read);
            if (response_body.size() > 4u * 1024u * 1024u)
                break;
        }
        if (!read_ok)
            break;

        result.status = status;
        result.body = std::move(response_body);
        result.transport_ok = true;
    } while (false);

    if (request != nullptr && ClearActiveRequest(request))
        WinHttpCloseHandle(request);
    if (connect != nullptr)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return result;
}

HttpResponse HttpGet(const std::wstring& host, const std::wstring& path_and_query,
                     const std::wstring& token, int tz_offset_seconds)
{
    wchar_t tz_buf[16];
    swprintf_s(tz_buf, L"%d", tz_offset_seconds);
    std::wstring headers;
    headers += L"Accept: application/json, text/plain, */*\r\n";
    headers += L"Referer: https://platform.deepseek.com/usage\r\n";
    headers += L"Origin: https://platform.deepseek.com\r\n";
    headers += L"Authorization: Bearer ";
    headers += token;
    headers += L"\r\n";
    headers += L"x-client-bundle-id: \r\n";
    headers += L"x-client-platform: desktop-win\r\n";
    headers += L"x-client-version: 0.3.0-rc.4\r\n";
    headers += L"x-client-locale: zh_CN\r\n";
    headers += L"x-client-timezone-offset: ";
    headers += tz_buf;
    headers += L"\r\n";
    return HttpRequest(L"GET", host, path_and_query, headers, std::string());
}

} // namespace dsapi
