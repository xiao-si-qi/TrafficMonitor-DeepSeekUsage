#include "OptionsDlg.h"
#include "Plugin.h"
#include "DeepSeekAuth.h"
#include <vector>
#include <memory>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <cwchar>

extern HMODULE g_hModule;

namespace {

const WORD IDC_EDIT_TOKEN = 101;
const WORD IDC_EDIT_INTERVAL = 102;
const WORD IDC_CHECK_SHOW = 103;
const WORD IDC_BTN_LOGIN = 104;
const WORD IDC_BTN_LOGOUT = 105;
const WORD IDC_STATIC_ACCOUNT_STATUS = 106;
const WORD IDC_STATIC_LOGIN_MSG = 107;

const UINT WM_APP_LOGIN_DONE = WM_APP + 1;

struct LoginThreadCtx {
    HWND hwnd;
    HANDLE cancel_event;
    std::wstring device_id;
};

const WORD ATOM_BUTTON = 0x0080;
const WORD ATOM_EDIT = 0x0081;
const WORD ATOM_STATIC = 0x0082;

class TemplateBuilder
{
public:
    std::vector<BYTE> data;

    void Word(WORD v)
    {
        data.push_back(static_cast<BYTE>(v & 0xFF));
        data.push_back(static_cast<BYTE>((v >> 8) & 0xFF));
    }
    void Dword(DWORD v)
    {
        for (int i = 0; i < 4; ++i)
            data.push_back(static_cast<BYTE>((v >> (8 * i)) & 0xFF));
    }
    void Short(short v) { Word(static_cast<WORD>(v)); }
    void Align4()
    {
        while ((data.size() % 4) != 0)
            data.push_back(0);
    }
    void WString(const wchar_t* s)
    {
        while (*s != L'\0')
        {
            Word(static_cast<WORD>(*s));
            ++s;
        }
        Word(0);
    }
    void Item(DWORD style, DWORD exstyle, short x, short y, short cx, short cy, WORD id, WORD atom, const wchar_t* text)
    {
        Align4();
        Dword(style);
        Dword(exstyle);
        Short(x);
        Short(y);
        Short(cx);
        Short(cy);
        Word(id);
        Word(0xFFFF);
        Word(atom);
        WString(text);
        Word(0); // no creation data
    }
};

std::vector<BYTE> BuildTemplate()
{
    TemplateBuilder b;

    const DWORD dlg_style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER;
    const DWORD static_style = WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX;
    const DWORD edit_style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
    const DWORD btn_style = WS_CHILD | WS_VISIBLE | WS_TABSTOP;

    const short kWidth = 350;
    const short kHeight = 228;
    const WORD kStaticId = static_cast<WORD>(-1);

    b.Dword(dlg_style);
    b.Dword(0);
    b.Word(15); // number of controls
    b.Short(0);
    b.Short(0);
    b.Short(kWidth);
    b.Short(kHeight);
    b.Word(0); // no menu
    b.Word(0); // default dialog class
    b.WString(L"DeepSeek 用量设置");
    // DS_SETFONT
    b.Word(9);
    b.WString(L"Microsoft YaHei UI");

    // ---- DeepSeek account login (browser OAuth, same flow as DeepSeek Harness) ----
    b.Item(static_style, 0, 12, 12, 326, 10, kStaticId, ATOM_STATIC, L"DeepSeek 账号登录（推荐）");
    b.Item(static_style, 0, 12, 26, 326, 10, IDC_STATIC_ACCOUNT_STATUS, ATOM_STATIC, L"状态：未登录");
    b.Item(btn_style | BS_PUSHBUTTON, 0, 12, 40, 100, 16, IDC_BTN_LOGIN, ATOM_BUTTON, L"浏览器登录 DeepSeek 账号");
    b.Item(btn_style | BS_PUSHBUTTON, 0, 116, 40, 56, 16, IDC_BTN_LOGOUT, ATOM_BUTTON, L"退出登录");
    b.Item(static_style, 0, 178, 43, 160, 10, IDC_STATIC_LOGIN_MSG, ATOM_STATIC, L"");

    // ---- separator ----
    b.Item(WS_CHILD | WS_VISIBLE | SS_ETCHEDHORZ, 0, 12, 64, 326, 1, kStaticId, ATOM_STATIC, L"");

    // ---- manual platform userToken (optional fallback) ----
    b.Item(static_style, 0, 12, 72, 326, 10, kStaticId, ATOM_STATIC, L"或手动填写网页 Token（userToken，可选）");

    const wchar_t* hint =
        L"获取：浏览器登录 platform.deepseek.com → 按 F12 → Application（应用）→ Local Storage\n"
        L"→ https://platform.deepseek.com → 复制 userToken 的 value（通常以 eyJ 开头）。\n"
        L"注意：不要填 sk- 开头的 API Key，它无法查询消耗金额。\n"
        L"Token 仅保存在本机插件配置目录中，不会上传到其他地方。";
    b.Item(static_style, 0, 12, 84, 326, 44, kStaticId, ATOM_STATIC, hint);

    b.Item(static_style, 0, 12, 134, 36, 10, kStaticId, ATOM_STATIC, L"Token:");
    b.Item(edit_style | ES_PASSWORD, 0, 50, 132, 288, 14, IDC_EDIT_TOKEN, ATOM_EDIT, L"");
    b.Item(btn_style | BS_AUTOCHECKBOX, 0, 50, 150, 90, 10, IDC_CHECK_SHOW, ATOM_BUTTON, L"显示 Token");

    b.Item(static_style, 0, 12, 172, 90, 10, kStaticId, ATOM_STATIC, L"刷新间隔（分钟）:");
    b.Item(edit_style | ES_NUMBER, 0, 104, 170, 48, 14, IDC_EDIT_INTERVAL, ATOM_EDIT, L"");

    b.Item(btn_style | BS_DEFPUSHBUTTON, 0, 226, 200, 50, 16, IDOK, ATOM_BUTTON, L"确定");
    b.Item(btn_style | BS_PUSHBUTTON, 0, 286, 200, 50, 16, IDCANCEL, ATOM_BUTTON, L"取消");

    return b.data;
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

int CurrentTzOffsetSeconds()
{
    SYSTEMTIME local_now{};
    SYSTEMTIME utc_now{};
    GetLocalTime(&local_now);
    GetSystemTime(&utc_now);
    const int64_t diff = SystemTimeToEpoch(local_now) - SystemTimeToEpoch(utc_now);
    return static_cast<int>(std::llround(static_cast<double>(diff) / 900.0) * 900);
}

} // namespace

COptionsDlg::COptionsDlg(HWND parent, const std::wstring& token, const std::wstring& account_token,
                         const std::wstring& device_id, int interval_minutes)
    : m_parent(parent), m_token(token), m_account_token(account_token), m_device_id(device_id), m_interval(interval_minutes)
{
}

COptionsDlg::~COptionsDlg()
{
    CancelLoginAndWait(nullptr);
}

INT_PTR COptionsDlg::ShowModal()
{
    std::vector<BYTE> tpl = BuildTemplate();
    return DialogBoxIndirectParamW(g_hModule, reinterpret_cast<LPCDLGTEMPLATEW>(tpl.data()),
        m_parent, DlgProc, reinterpret_cast<LPARAM>(this));
}

void COptionsDlg::UpdateAccountUi(HWND hwnd, const wchar_t* message)
{
    if (!m_account_token.empty())
    {
        SetDlgItemTextW(hwnd, IDC_STATIC_ACCOUNT_STATUS, L"状态：已登录 DeepSeek 账号");
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_LOGOUT), TRUE);
    }
    else
    {
        SetDlgItemTextW(hwnd, IDC_STATIC_ACCOUNT_STATUS, L"状态：未登录");
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_LOGOUT), FALSE);
    }
    EnableWindow(GetDlgItem(hwnd, IDC_BTN_LOGIN), m_login_in_progress ? FALSE : TRUE);
    if (message != nullptr)
        SetDlgItemTextW(hwnd, IDC_STATIC_LOGIN_MSG, message);
}

void COptionsDlg::OnLoginClicked(HWND hwnd)
{
    if (m_login_in_progress)
        return;
    m_login_in_progress = true;
    m_login_cancel_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    UpdateAccountUi(hwnd, L"正在打开浏览器，请在浏览器中完成登录授权…");

    auto* ctx = new LoginThreadCtx{ hwnd, m_login_cancel_event, m_device_id };
    m_login_thread = CreateThread(nullptr, 0, LoginThreadProc, ctx, 0, nullptr);
    if (m_login_thread == nullptr)
    {
        delete ctx;
        CloseHandle(m_login_cancel_event);
        m_login_cancel_event = nullptr;
        m_login_in_progress = false;
        UpdateAccountUi(hwnd, L"无法启动登录线程");
    }
}

DWORD WINAPI COptionsDlg::LoginThreadProc(LPVOID param)
{
    auto* ctx = static_cast<LoginThreadCtx*>(param);
    const HWND hwnd = ctx->hwnd;
    const HANDLE cancel_event = ctx->cancel_event;
    const std::wstring device_id = ctx->device_id;
    delete ctx;

    auto* result = new OAuthLoginResult(dsauth::LoginDeepSeekAccount(cancel_event, device_id, CurrentTzOffsetSeconds()));
    PostMessageW(hwnd, WM_APP_LOGIN_DONE, 0, reinterpret_cast<LPARAM>(result));
    return 0;
}

void COptionsDlg::OnLoginDone(HWND hwnd, void* result_ptr)
{
    if (m_login_thread != nullptr)
    {
        CloseHandle(m_login_thread);
        m_login_thread = nullptr;
    }
    if (m_login_cancel_event != nullptr)
    {
        CloseHandle(m_login_cancel_event);
        m_login_cancel_event = nullptr;
    }
    m_login_in_progress = false;

    std::unique_ptr<OAuthLoginResult> result(static_cast<OAuthLoginResult*>(result_ptr));
    if (result && result->ok)
    {
        m_account_token = result->account_token;
        if (!result->device_id.empty())
            m_device_id = result->device_id;
        std::wstring msg = result->user_name.empty() ? L"登录成功" : (L"登录成功：" + result->user_name);
        UpdateAccountUi(hwnd, msg.c_str());
    }
    else
    {
        std::wstring msg = L"登录失败：";
        msg += result ? result->error : L"未知错误";
        UpdateAccountUi(hwnd, msg.c_str());
    }
}

void COptionsDlg::CancelLoginAndWait(HWND hwnd)
{
    if (!m_login_in_progress)
        return;
    if (m_login_cancel_event != nullptr)
        SetEvent(m_login_cancel_event);
    if (m_login_thread != nullptr)
    {
        WaitForSingleObject(m_login_thread, 5000);
        CloseHandle(m_login_thread);
        m_login_thread = nullptr;
    }
    if (m_login_cancel_event != nullptr)
    {
        CloseHandle(m_login_cancel_event);
        m_login_cancel_event = nullptr;
    }
    m_login_in_progress = false;
    if (hwnd != nullptr)
    {
        MSG msg;
        while (PeekMessageW(&msg, hwnd, WM_APP_LOGIN_DONE, WM_APP_LOGIN_DONE, PM_REMOVE))
        {
            delete reinterpret_cast<OAuthLoginResult*>(msg.lParam);
        }
    }
}

INT_PTR CALLBACK COptionsDlg::DlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_INITDIALOG)
    {
        COptionsDlg* self = reinterpret_cast<COptionsDlg*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(self));
        SetDlgItemTextW(hwnd, IDC_EDIT_TOKEN, self->m_token.c_str());
        SetDlgItemTextW(hwnd, IDC_EDIT_INTERVAL, std::to_wstring(self->m_interval).c_str());
        SendDlgItemMessageW(hwnd, IDC_EDIT_TOKEN, EM_SETLIMITTEXT, 8192, 0);
        SendDlgItemMessageW(hwnd, IDC_EDIT_INTERVAL, EM_SETLIMITTEXT, 4, 0);
        SendDlgItemMessageW(hwnd, IDC_EDIT_TOKEN, EM_SETSEL, 0, -1);
        self->UpdateAccountUi(hwnd);
        if (self->m_account_token.empty())
            SetFocus(GetDlgItem(hwnd, IDC_BTN_LOGIN));
        else
            SetFocus(GetDlgItem(hwnd, IDC_EDIT_TOKEN));
        return FALSE;
    }
    if (msg == WM_APP_LOGIN_DONE)
    {
        COptionsDlg* self = reinterpret_cast<COptionsDlg*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (self != nullptr)
            self->OnLoginDone(hwnd, reinterpret_cast<void*>(lParam));
        return TRUE;
    }

    COptionsDlg* self = reinterpret_cast<COptionsDlg*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (self == nullptr)
        return FALSE;

    switch (msg)
    {
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDOK:
        {
            wchar_t buf[32] = {};
            GetDlgItemTextW(hwnd, IDC_EDIT_INTERVAL, buf, _countof(buf));
            const int interval = _wtoi(buf);
            if (interval < 1 || interval > 120)
            {
                MessageBoxW(hwnd, L"刷新间隔请输入 1 到 120 之间的整数。", L"DeepSeek 用量", MB_OK | MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd, IDC_EDIT_INTERVAL));
                SendDlgItemMessageW(hwnd, IDC_EDIT_INTERVAL, EM_SETSEL, 0, -1);
                return TRUE;
            }
            const int len = GetWindowTextLengthW(GetDlgItem(hwnd, IDC_EDIT_TOKEN));
            std::wstring token;
            if (len > 0)
            {
                std::vector<wchar_t> text(static_cast<size_t>(len) + 1, L'\0');
                GetDlgItemTextW(hwnd, IDC_EDIT_TOKEN, text.data(), len + 1);
                token = text.data();
            }
            const std::wstring normalized = NormalizeToken(token);
            if (self->m_account_token.empty() && normalized.size() >= 3 && _wcsnicmp(normalized.c_str(), L"sk-", 3) == 0)
            {
                MessageBoxW(hwnd,
                    L"你填写的看起来是 DeepSeek API Key（sk- 开头）。\n"
                    L"查询消耗金额和余额需要 DeepSeek 账号登录或网页登录的 userToken（通常以 eyJ 开头）。\n\n"
                    L"可以直接点击上方的「浏览器登录 DeepSeek 账号」，无需手动填写 Token。",
                    L"DeepSeek 用量", MB_OK | MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd, IDC_EDIT_TOKEN));
                SendDlgItemMessageW(hwnd, IDC_EDIT_TOKEN, EM_SETSEL, 0, -1);
                return TRUE;
            }
            self->m_token = token;
            self->m_interval = interval;
            self->CancelLoginAndWait(hwnd);
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            self->CancelLoginAndWait(hwnd);
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        case IDC_BTN_LOGIN:
            self->OnLoginClicked(hwnd);
            return TRUE;
        case IDC_BTN_LOGOUT:
            if (!self->m_account_token.empty())
            {
                if (MessageBoxW(hwnd, L"确定退出 DeepSeek 账号登录吗？\n（点击「确定」保存设置后生效）",
                    L"DeepSeek 用量", MB_YESNO | MB_ICONQUESTION) == IDYES)
                {
                    self->m_account_token.clear();
                    self->UpdateAccountUi(hwnd, L"已退出账号登录，点击「确定」保存");
                }
            }
            return TRUE;
        case IDC_CHECK_SHOW:
        {
            const bool show = SendDlgItemMessageW(hwnd, IDC_CHECK_SHOW, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SendDlgItemMessageW(hwnd, IDC_EDIT_TOKEN, EM_SETPASSWORDCHAR, show ? 0 : static_cast<WPARAM>(L'\u25CF'), 0);
            InvalidateRect(GetDlgItem(hwnd, IDC_EDIT_TOKEN), nullptr, TRUE);
            return TRUE;
        }
        default:
            break;
        }
        break;
    case WM_CLOSE:
        self->CancelLoginAndWait(hwnd);
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    default:
        break;
    }
    return FALSE;
}
