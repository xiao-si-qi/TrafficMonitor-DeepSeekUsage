#pragma once
#include <windows.h>
#include <string>

class COptionsDlg
{
public:
    COptionsDlg(HWND parent, const std::wstring& token, const std::wstring& account_token,
                const std::wstring& device_id, int interval_minutes);
    ~COptionsDlg();

    INT_PTR ShowModal();

    const std::wstring& GetToken() const { return m_token; }
    const std::wstring& GetAccountToken() const { return m_account_token; }
    const std::wstring& GetDeviceId() const { return m_device_id; }
    int GetIntervalMinutes() const { return m_interval; }

private:
    static INT_PTR CALLBACK DlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static DWORD WINAPI LoginThreadProc(LPVOID param);

    void OnLoginClicked(HWND hwnd);
    void OnLoginDone(HWND hwnd, void* result_ptr);
    void UpdateAccountUi(HWND hwnd, const wchar_t* message = nullptr);
    void CancelLoginAndWait(HWND hwnd);

    HWND m_parent;
    std::wstring m_token;
    std::wstring m_account_token;
    std::wstring m_device_id;
    int m_interval;

    HANDLE m_login_cancel_event = nullptr;
    HANDLE m_login_thread = nullptr;
    bool m_login_in_progress = false;
};
