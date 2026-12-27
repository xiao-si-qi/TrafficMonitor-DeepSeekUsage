#include "Plugin.h"
#include "DeepSeekApi.h"
#include "DeepSeekAuth.h"
#include "PeakTime.h"
#include "OptionsDlg.h"
#include "resource.h"

#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

extern HMODULE g_hModule;

namespace {

const wchar_t* kIniSection = L"DeepSeek";
const wchar_t* kIniFileName = L"DeepSeekUsage.ini";
const wchar_t* kUsagePageUrl = L"https://platform.deepseek.com/usage";
const wchar_t* kPlatformHost = L"platform.deepseek.com";

std::wstring Trim(const std::wstring& s)
{
    size_t b = 0;
    size_t e = s.size();
    auto is_space = [](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0xFEFF;
    };
    while (b < e && is_space(s[b]))
        ++b;
    while (e > b && is_space(s[e - 1]))
        --e;
    return s.substr(b, e - b);
}

int64_t SystemTimeToEpoch(const SYSTEMTIME& st)
{
    FILETIME ft;
    if (!SystemTimeToFileTime(&st, &ft))
        return 0;
    ULARGE_INTEGER ui;
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return static_cast<int64_t>((ui.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

std::wstring FormatMoney(double value, const std::wstring& currency)
{
    if (std::fabs(value) < 0.005)
        value = 0.0;
    const wchar_t* sign = value < 0 ? L"-" : L"";
    const double amount = std::fabs(value);
    wchar_t buf[64];
    if (currency.empty() || currency == L"CNY")
        swprintf_s(buf, L"%s\u00A5%.2f", sign, amount);
    else if (currency == L"USD")
        swprintf_s(buf, L"%s$%.2f", sign, amount);
    else
        swprintf_s(buf, L"%s%s %.2f", sign, currency.c_str(), amount);
    return buf;
}

} // namespace

std::wstring NormalizeToken(std::wstring text)
{
    text = Trim(text);
    if (text.empty())
        return text;

    // Pasted a localStorage entry such as {"value":"eyJ...","__version":"0"}
    if (text.find(L'"') != std::wstring::npos)
    {
        size_t pos = text.find(L"\"value\"");
        if (pos == std::wstring::npos)
            pos = text.find(L"\"token\"");
        if (pos != std::wstring::npos)
        {
            size_t colon = text.find(L':', pos);
            if (colon != std::wstring::npos)
            {
                size_t q1 = text.find(L'"', colon + 1);
                if (q1 != std::wstring::npos)
                {
                    size_t q2 = text.find(L'"', q1 + 1);
                    if (q2 != std::wstring::npos)
                        text = text.substr(q1 + 1, q2 - q1 - 1);
                }
            }
        }
    }

    while (text.size() >= 2 && ((text.front() == L'"' && text.back() == L'"') ||
                                (text.front() == L'\'' && text.back() == L'\'')))
    {
        text = Trim(text.substr(1, text.size() - 2));
    }

    if (text.size() > 7 && _wcsnicmp(text.c_str(), L"Bearer ", 7) == 0)
        text = Trim(text.substr(7));

    return text;
}

/////////////////////////////////////////////////////////////////////////////////////////////////
CDeepSeekPlugin& CDeepSeekPlugin::Instance()
{
    static CDeepSeekPlugin instance;
    return instance;
}

CDeepSeekPlugin::CDeepSeekPlugin()
    : m_today_item(this, 0), m_cost30_item(this, 1), m_balance_item(this, 2), m_peak_item(this, 3)
{
    wcscpy_s(m_value_today[0], L"--");
    wcscpy_s(m_value_30d[0], L"--");
    wcscpy_s(m_value_balance[0], L"--");
    wcscpy_s(m_tooltip[0], L"DeepSeek 用量\n正在获取数据...");
}

CDeepSeekPlugin::~CDeepSeekPlugin()
{
    Shutdown(true);
}

IPluginItem* CDeepSeekPlugin::GetItem(int index)
{
    switch (index)
    {
    case 0:
        return &m_today_item;
    case 1:
        return &m_cost30_item;
    case 2:
        return &m_balance_item;
    case 3:
        return &m_peak_item;
    default:
        break;
    }
    return nullptr;
}

void CDeepSeekPlugin::DataRequired()
{
    EnsureStarted();
}

void CDeepSeekPlugin::OnInitialize(ITrafficMonitor* pApp)
{
    m_app = pApp;
    if (m_config_dir.empty() && pApp != nullptr)
    {
        const wchar_t* dir = pApp->GetPluginConfigDir();
        if (dir != nullptr)
            m_config_dir = dir;
    }
    EnsureStarted();
}

void CDeepSeekPlugin::OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data)
{
    if (index == EI_CONFIG_DIR && data != nullptr)
    {
        if (m_config_dir.empty())
            m_config_dir = data;
        if (!m_config_loaded)
            LoadConfig();
    }
}

void CDeepSeekPlugin::EnsureStarted()
{
    std::lock_guard<std::mutex> start_lock(m_start_mutex);
    if (m_started.load())
        return;

    if (m_config_dir.empty() && m_app != nullptr)
    {
        const wchar_t* dir = m_app->GetPluginConfigDir();
        if (dir != nullptr)
            m_config_dir = dir;
    }
    if (!m_config_loaded)
        LoadConfig();

    m_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_refresh_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (m_stop_event == nullptr || m_refresh_event == nullptr)
        return;
    m_thread = CreateThread(nullptr, 0, WorkerProc, this, 0, &m_thread_id);
    m_started.store(m_thread != nullptr);
}

void CDeepSeekPlugin::LoadConfig()
{
    if (m_config_dir.empty())
        return;
    if (m_config_dir.back() != L'\\' && m_config_dir.back() != L'/')
        m_config_dir += L'\\';

    const std::wstring path = m_config_dir + kIniFileName;
    wchar_t token_buf[8192] = {};
    wchar_t account_token_buf[8192] = {};
    wchar_t device_id_buf[128] = {};
    wchar_t holidays_buf[2048] = {};
    GetPrivateProfileStringW(kIniSection, L"Token", L"", token_buf, _countof(token_buf), path.c_str());
    GetPrivateProfileStringW(kIniSection, L"AccountToken", L"", account_token_buf, _countof(account_token_buf), path.c_str());
    GetPrivateProfileStringW(kIniSection, L"DeviceId", L"", device_id_buf, _countof(device_id_buf), path.c_str());
    GetPrivateProfileStringW(kIniSection, L"Holidays", L"", holidays_buf, _countof(holidays_buf), path.c_str());
    int interval = GetPrivateProfileIntW(kIniSection, L"IntervalMinutes", 5, path.c_str());
    interval = std::min(120, std::max(1, interval));

    std::vector<int> extra_holidays;
    {
        const std::wstring spec = holidays_buf;
        size_t pos = 0;
        while (pos <= spec.size())
        {
            size_t comma = spec.find(L',', pos);
            if (comma == std::wstring::npos)
                comma = spec.size();
            const std::wstring item = Trim(spec.substr(pos, comma - pos));
            int y = 0, m = 0, d = 0;
            if (swscanf_s(item.c_str(), L"%d-%d-%d", &y, &m, &d) == 3 && y >= 2000 && m >= 1 && m <= 12 && d >= 1 && d <= 31)
            {
                const int key = y * 10000 + m * 100 + d;
                if (std::find(extra_holidays.begin(), extra_holidays.end(), key) == extra_holidays.end())
                    extra_holidays.push_back(key);
            }
            pos = comma + 1;
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_config_mutex);
        m_token = NormalizeToken(token_buf);
        m_account_token = Trim(account_token_buf);
        m_device_id = Trim(device_id_buf);
        m_extra_holidays = std::move(extra_holidays);
        m_interval_minutes = interval;
    }
    m_config_loaded = true;

    // Create a default config file on first run so it is easy to find.
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        SaveConfig();
}

void CDeepSeekPlugin::SaveConfig()
{
    if (m_config_dir.empty())
        return;
    std::wstring token;
    std::wstring account_token;
    std::wstring device_id;
    int interval = 5;
    {
        std::lock_guard<std::mutex> lock(m_config_mutex);
        token = m_token;
        account_token = m_account_token;
        device_id = m_device_id;
        interval = m_interval_minutes;
    }
    const std::wstring path = m_config_dir + kIniFileName;
    WritePrivateProfileStringW(kIniSection, L"Token", token.c_str(), path.c_str());
    WritePrivateProfileStringW(kIniSection, L"AccountToken", account_token.c_str(), path.c_str());
    WritePrivateProfileStringW(kIniSection, L"DeviceId", device_id.c_str(), path.c_str());
    WritePrivateProfileStringW(kIniSection, L"IntervalMinutes", std::to_wstring(interval).c_str(), path.c_str());
}

void CDeepSeekPlugin::SetAccountSession(const std::wstring& account_token, const std::wstring& device_id)
{
    std::lock_guard<std::mutex> lock(m_config_mutex);
    m_account_token = Trim(account_token);
    if (!device_id.empty())
        m_device_id = Trim(device_id);
}

ITMPlugin::OptionReturn CDeepSeekPlugin::ShowOptionsDialog(void* hParent)
{
    std::wstring token;
    std::wstring account_token;
    std::wstring device_id;
    int interval = 5;
    {
        std::lock_guard<std::mutex> lock(m_config_mutex);
        token = m_token;
        account_token = m_account_token;
        device_id = m_device_id;
        interval = m_interval_minutes;
    }

    COptionsDlg dlg(static_cast<HWND>(hParent), token, account_token, device_id, interval);
    if (dlg.ShowModal() != IDOK)
        return OR_OPTION_UNCHANGED;

    {
        std::lock_guard<std::mutex> lock(m_config_mutex);
        m_token = NormalizeToken(dlg.GetToken());
        m_account_token = Trim(dlg.GetAccountToken());
        if (!dlg.GetDeviceId().empty())
            m_device_id = Trim(dlg.GetDeviceId());
        m_interval_minutes = std::min(120, std::max(1, dlg.GetIntervalMinutes()));
    }
    SaveConfig();
    RequestRefresh();
    return OR_OPTION_CHANGED;
}

void* CDeepSeekPlugin::GetPluginIcon()
{
    int size = 16;
    if (m_app != nullptr)
    {
        const int dpi = m_app->GetDPI(ITrafficMonitor::DPI_TASKBAR);
        if (dpi > 0)
            size = dpi * 16 / 96;
    }
    if (m_plugin_icon != nullptr && m_plugin_icon_size == size)
        return m_plugin_icon;
    if (m_plugin_icon != nullptr)
    {
        DestroyIcon(m_plugin_icon);
        m_plugin_icon = nullptr;
    }
    m_plugin_icon = static_cast<HICON>(LoadImageW(g_hModule, MAKEINTRESOURCEW(IDI_DEEPSEEK_LOGO), IMAGE_ICON,
        size, size, LR_DEFAULTCOLOR));
    m_plugin_icon_size = m_plugin_icon != nullptr ? size : 0;
    return m_plugin_icon;
}

const wchar_t* CDeepSeekPlugin::GetInfo(PluginInfoIndex index)
{
    switch (index)
    {
    case TMI_NAME:
        return L"DeepSeek 用量";
    case TMI_DESCRIPTION:
        return L"在任务栏显示 DeepSeek 今日消耗金额、最近 30 天消耗金额、账户余额和峰谷时段";
    case TMI_AUTHOR:
        return L"";
    case TMI_COPYRIGHT:
        return L"";
    case TMI_VERSION:
        return L"1.2.0";
    case TMI_URL:
        return L"https://platform.deepseek.com/usage";
    default:
        break;
    }
    return L"";
}

const wchar_t* CDeepSeekPlugin::GetTooltipInfo()
{
    return m_tooltip[m_published.load(std::memory_order_acquire)];
}

const wchar_t* CDeepSeekPlugin::GetValueText(int kind) const
{
    const int slot = m_published.load(std::memory_order_acquire);
    switch (kind)
    {
    case 0: return m_value_today[slot];
    case 1: return m_value_30d[slot];
    case 2: return m_value_balance[slot];
    case 3: return IsPeakNow() ? L"峰时" : L"谷时";
    default: break;
    }
    return L"";
}

int CDeepSeekPlugin::GetCommandCount()
{
    return 3;
}

const wchar_t* CDeepSeekPlugin::GetCommandName(int command_index)
{
    switch (command_index)
    {
    case 0: return L"立即刷新";
    case 1: return L"打开 DeepSeek 用量页面";
    case 2: return L"设置...";
    default: break;
    }
    return nullptr;
}

void CDeepSeekPlugin::OnPluginCommand(int command_index, void* hWnd, void* /*para*/)
{
    switch (command_index)
    {
    case 0:
        RequestRefresh();
        break;
    case 1:
        OpenUsagePage();
        break;
    case 2:
        ShowOptionsDialog(hWnd);
        break;
    default:
        break;
    }
}

void CDeepSeekPlugin::RequestRefresh()
{
    if (m_refresh_event != nullptr)
        SetEvent(m_refresh_event);
}

void CDeepSeekPlugin::OpenUsagePage()
{
    ShellExecuteW(nullptr, L"open", kUsagePageUrl, nullptr, nullptr, SW_SHOWNORMAL);
}

void CDeepSeekPlugin::Shutdown(bool process_terminating)
{
    if (m_started.load())
        dsapi::CancelActiveRequests();
    if (m_stop_event != nullptr)
        SetEvent(m_stop_event);
    if (process_terminating)
        return;
    HANDLE th = m_thread;
    if (th != nullptr && m_thread_id != GetCurrentThreadId())
        WaitForSingleObject(th, 30000);
}

void CDeepSeekPlugin::Publish(const std::wstring& today, const std::wstring& cost30,
                              const std::wstring& balance, const std::wstring& tooltip)
{
    static std::mutex write_mutex;
    std::lock_guard<std::mutex> lock(write_mutex);
    const int next = 1 - m_published.load(std::memory_order_relaxed);
    wcsncpy_s(m_value_today[next], today.c_str(), _TRUNCATE);
    wcsncpy_s(m_value_30d[next], cost30.c_str(), _TRUNCATE);
    wcsncpy_s(m_value_balance[next], balance.c_str(), _TRUNCATE);
    wcsncpy_s(m_tooltip[next], tooltip.c_str(), _TRUNCATE);
    m_published.store(next, std::memory_order_release);
}

DWORD WINAPI CDeepSeekPlugin::WorkerProc(LPVOID param)
{
    static_cast<CDeepSeekPlugin*>(param)->WorkerLoop();
    return 0;
}

void CDeepSeekPlugin::WorkerLoop()
{
    std::wstring last_success_time;
    for (;;)
    {
        DoRefresh(last_success_time);

        int interval = 5;
        {
            std::lock_guard<std::mutex> lock(m_config_mutex);
            interval = m_interval_minutes;
        }
        interval = std::min(120, std::max(1, interval));

        HANDLE handles[2] = { m_stop_event, m_refresh_event };
        const DWORD wait_result = WaitForMultipleObjects(2, handles, FALSE, static_cast<DWORD>(interval) * 60u * 1000u);
        if (wait_result == WAIT_OBJECT_0)
            break;
        if (wait_result == WAIT_OBJECT_0 + 1)
            ResetEvent(m_refresh_event);
    }
}

namespace {

peaktime::CivilTime GetBeijingNow()
{
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    FILETIME ft{};
    SystemTimeToFileTime(&utc, &ft);
    ULARGE_INTEGER ui;
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    ui.QuadPart += 8ULL * 3600ULL * 10000000ULL; // UTC+8
    ft.dwLowDateTime = ui.LowPart;
    ft.dwHighDateTime = ui.HighPart;
    SYSTEMTIME bj{};
    FileTimeToSystemTime(&ft, &bj);
    peaktime::CivilTime t;
    t.year = bj.wYear;
    t.month = bj.wMonth;
    t.day = bj.wDay;
    t.weekday = bj.wDayOfWeek;
    t.minutes = bj.wHour * 60 + bj.wMinute;
    return t;
}

bool IsAuthErrorText(const std::wstring& text)
{
    return text.find(L"40002") != std::wstring::npos || text.find(L"40003") != std::wstring::npos ||
        text.find(L"登录已失效") != std::wstring::npos;
}

const wchar_t* kAccountExpiredMessage = L"DeepSeek 账号登录已失效，请在插件设置中重新登录 DeepSeek 账号";
const wchar_t* kCostRejectedByAccount = L"账号 Token 未能查询消耗金额（登录可能已失效）。请在插件设置中重新登录 DeepSeek 账号，或同时填写网页 Token（userToken）作为回退";

} // namespace

bool CDeepSeekPlugin::IsPeakNow() const
{
    const peaktime::CivilTime now = GetBeijingNow();
    std::vector<int> extra_holidays;
    {
        std::lock_guard<std::mutex> lock(m_config_mutex);
        extra_holidays = m_extra_holidays;
    }
    return peaktime::IsPeak(now, extra_holidays.empty() ? nullptr : extra_holidays.data(), extra_holidays.size());
}

void CDeepSeekPlugin::AppendPeriodTooltip(std::wstring& tooltip) const
{
    tooltip += L"\n当前时段: ";
    tooltip += IsPeakNow() ? L"峰时（标准价）" : L"谷时（优惠价，峰时的一半）";
    tooltip += L"\n峰时定义: 北京时间周一至周五 09:00-12:00、14:00-18:00（不含法定节假日）";
}

void CDeepSeekPlugin::DoRefresh(std::wstring& last_success_time)
{
    std::wstring user_token;
    std::wstring account_token;
    std::wstring preferred_currency;
    {
        std::lock_guard<std::mutex> lock(m_config_mutex);
        user_token = m_token;
        account_token = m_account_token;
        preferred_currency = m_preferred_currency;
    }

    const bool has_account = !account_token.empty();
    const bool user_is_api_key = user_token.size() >= 3 && _wcsnicmp(user_token.c_str(), L"sk-", 3) == 0;
    const bool has_user = !user_token.empty() && !user_is_api_key;

    if (!has_account && user_token.empty())
    {
        std::wstring tip = L"DeepSeek 用量\n未登录\n请在「选项 → 常规设置 → 插件管理」中选中「DeepSeek 用量」→「选项设置」，"
            L"点击「浏览器登录 DeepSeek 账号」，或手动填写网页 Token（userToken）";
        AppendPeriodTooltip(tip);
        Publish(L"--", L"--", L"--", tip);
        return;
    }

    if (!has_account && !has_user)
    {
        std::wstring tip = L"DeepSeek 用量\n当前填写的 Token 以 sk- 开头，看起来是 API Key，而 API Key 无法查询消耗金额。\n"
            L"请在插件设置中点击「浏览器登录 DeepSeek 账号」，\n"
            L"或改用 platform.deepseek.com 网页登录的 userToken（通常以 eyJ 开头）。";
        AppendPeriodTooltip(tip);
        Publish(L"--", L"--", L"--", tip);
        return;
    }

    SYSTEMTIME local_now{};
    SYSTEMTIME utc_now{};
    GetLocalTime(&local_now);
    GetSystemTime(&utc_now);
    const int64_t utc_epoch = SystemTimeToEpoch(utc_now);
    const int64_t local_wall_epoch = SystemTimeToEpoch(local_now);
    const int tz_offset = static_cast<int>(std::llround(static_cast<double>(local_wall_epoch - utc_epoch) / 900.0) * 900);
    const int64_t seconds_into_day = local_now.wHour * 3600LL + local_now.wMinute * 60LL + local_now.wSecond;
    const int64_t today_start = utc_epoch - seconds_into_day;
    const int64_t window_start = today_start - 29LL * 86400LL;
    const int64_t window_end = today_start + 86400LL;

    const int cur_slot = m_published.load(std::memory_order_acquire);
    std::wstring today_text = m_value_today[cur_slot];
    std::wstring cost30_text = m_value_30d[cur_slot];
    std::wstring balance_text = m_value_balance[cur_slot];
    std::wstring error_text;
    bool any_success = false;

    auto append_error = [&](const std::wstring& error) {
        if (error.empty())
            return;
        if (!error_text.empty())
            error_text += L"\n　　";
        error_text += error;
    };

    auto make_headers = [&](bool account_mode, const std::wstring& token) {
        std::wstring headers = dsauth::BuildClientHeaders(tz_offset, false);
        if (account_mode)
            headers += L"x-dsh-auth-token: " + token + L"\r\n";
        else
            headers += L"Authorization: Bearer " + token + L"\r\n";
        return headers;
    };

    // 1) Today and last-30-days cost
    struct CostAttempt {
        bool ok = false;
        bool used_account = false;
        dsapi::ParsedCost parsed;
        std::wstring error;
    };
    auto try_cost = [&](bool account_mode) -> CostAttempt {
        CostAttempt attempt;
        attempt.used_account = account_mode;
        wchar_t path[256];
        swprintf_s(path, L"/api/v0/usage/by_api_key/cost?start=%lld&end=%lld&tz=%d", window_start, window_end, tz_offset);
        const dsapi::HttpResponse response = dsapi::HttpRequest(L"GET", kPlatformHost, path,
            make_headers(account_mode, account_mode ? account_token : user_token), std::string());
        if (!response.transport_ok)
        {
            wchar_t error[128];
            swprintf_s(error, L"消耗: 网络请求失败（WinHTTP 错误 %lu）", response.win32_error);
            attempt.error = error;
            return attempt;
        }
        if (response.status != 200)
        {
            wchar_t error[128];
            if (response.status == 401 || response.status == 403)
                swprintf_s(error, L"消耗: HTTP %lu（登录已失效）", response.status);
            else
                swprintf_s(error, L"消耗: HTTP %lu", response.status);
            attempt.error = error;
            return attempt;
        }
        attempt.parsed = dsapi::ParseCostResponse(response.body, preferred_currency);
        attempt.ok = attempt.parsed.ok;
        if (!attempt.ok)
            attempt.error = L"消耗: " + attempt.parsed.error;
        return attempt;
    };
    do
    {
        CostAttempt attempt = try_cost(has_account);
        // The account token is preferred; if the usage endpoint rejects it, fall back
        // to the manually configured platform userToken when one is available.
        if (!attempt.ok && attempt.used_account && has_user && IsAuthErrorText(attempt.error))
        {
            CostAttempt fallback = try_cost(false);
            if (fallback.ok)
                attempt = std::move(fallback);
        }
        if (!attempt.ok)
        {
            if (attempt.used_account && IsAuthErrorText(attempt.error))
                append_error(L"消耗: " + std::wstring(kCostRejectedByAccount));
            else
                append_error(attempt.error);
            break;
        }
        const double today_cost = dsapi::SumCostSince(attempt.parsed.buckets, today_start);
        const double cost_30d = dsapi::SumCostSince(attempt.parsed.buckets, window_start);
        const std::wstring currency = attempt.parsed.currency.empty() ? L"CNY" : attempt.parsed.currency;
        {
            std::lock_guard<std::mutex> lock(m_config_mutex);
            m_preferred_currency = currency;
        }
        today_text = FormatMoney(today_cost, currency);
        cost30_text = FormatMoney(cost_30d, currency);
        any_success = true;
    } while (false);

    // 2) Wallet balance
    do
    {
        const dsapi::HttpResponse response = dsapi::HttpRequest(L"GET", kPlatformHost, L"/api/v0/users/get_user_summary",
            make_headers(has_account, has_account ? account_token : user_token), std::string());
        if (!response.transport_ok)
        {
            wchar_t error[128];
            swprintf_s(error, L"余额: 网络请求失败（WinHTTP 错误 %lu）", response.win32_error);
            append_error(error);
            break;
        }
        if (response.status != 200)
        {
            wchar_t error[128];
            if (response.status == 401 || response.status == 403)
                swprintf_s(error, L"余额: HTTP %lu（登录已失效）", response.status);
            else
                swprintf_s(error, L"余额: HTTP %lu", response.status);
            append_error(error);
            break;
        }
        const dsapi::ParsedBalance parsed = dsapi::ParseSummaryResponse(response.body, preferred_currency);
        if (!parsed.ok)
        {
            if (has_account && IsAuthErrorText(parsed.error))
                append_error(L"余额: " + std::wstring(kAccountExpiredMessage));
            else
                append_error(L"余额: " + parsed.error);
            break;
        }
        balance_text = FormatMoney(parsed.balance, parsed.currency.empty() ? L"CNY" : parsed.currency);
        any_success = true;
    } while (false);

    if (any_success)
    {
        wchar_t time_buf[32];
        swprintf_s(time_buf, L"%02u:%02u:%02u", local_now.wHour, local_now.wMinute, local_now.wSecond);
        last_success_time = time_buf;
    }

    std::wstring tooltip = L"DeepSeek 用量\n今日: ";
    tooltip += today_text;
    tooltip += L"\n近30天(含今日): ";
    tooltip += cost30_text;
    tooltip += L"\n余额: ";
    tooltip += balance_text;
    if (!last_success_time.empty())
    {
        tooltip += L"\n更新于 ";
        tooltip += last_success_time;
    }
    if (!error_text.empty())
    {
        tooltip += L"\n刷新失败: ";
        tooltip += error_text;
    }
    else if (last_success_time.empty())
    {
        tooltip += L"\n尚未成功获取数据";
    }
    AppendPeriodTooltip(tooltip);
    Publish(today_text, cost30_text, balance_text, tooltip);
}

/////////////////////////////////////////////////////////////////////////////////////////////////
const wchar_t* CCostItem::GetItemName() const
{
    switch (m_kind)
    {
    case 0: return L"DeepSeek 今日消耗";
    case 1: return L"DeepSeek 近30天消耗";
    case 2: return L"DeepSeek 余额";
    case 3: return L"DeepSeek 峰谷时段";
    default: break;
    }
    return L"";
}

const wchar_t* CCostItem::GetItemId() const
{
    switch (m_kind)
    {
    case 0: return L"DeepSeekTodayCost";
    case 1: return L"DeepSeek30DaysCost";
    case 2: return L"DeepSeekBalance";
    case 3: return L"DeepSeekPeakStatus";
    default: break;
    }
    return L"";
}

const wchar_t* CCostItem::GetItemLableText() const
{
    switch (m_kind)
    {
    case 0: return L"今日:";
    case 1: return L"30天:";
    case 2: return L"余额:";
    case 3: return L"时段:";
    default: break;
    }
    return L"";
}

const wchar_t* CCostItem::GetItemValueText() const
{
    return m_plugin->GetValueText(m_kind);
}

const wchar_t* CCostItem::GetItemValueSampleText() const
{
    if (m_kind == 0)
        return L"\u00A5999.99";
    if (m_kind == 3)
        return L"峰时";
    return L"\u00A59999.99";
}

int CCostItem::OnMouseEvent(MouseEventType type, int /*x*/, int /*y*/, void* /*hWnd*/, int /*flag*/)
{
    if (type == MT_DBCLICKED)
    {
        ShellExecuteW(nullptr, L"open", kUsagePageUrl, nullptr, nullptr, SW_SHOWNORMAL);
        return 1;
    }
    return 0;
}
