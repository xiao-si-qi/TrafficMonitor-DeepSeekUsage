#pragma once
#include "PluginInterface.h"
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

class CDeepSeekPlugin;

class CCostItem : public IPluginItem
{
public:
    CCostItem(CDeepSeekPlugin* plugin, int kind) : m_plugin(plugin), m_kind(kind) {}

    const wchar_t* GetItemName() const override;
    const wchar_t* GetItemId() const override;
    const wchar_t* GetItemLableText() const override;
    const wchar_t* GetItemValueText() const override;
    const wchar_t* GetItemValueSampleText() const override;
    int OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag) override;

private:
    CDeepSeekPlugin* m_plugin;
    int m_kind; // 0: today, 1: last 30 days, 2: balance, 3: peak/off-peak status
};

class CDeepSeekPlugin : public ITMPlugin
{
public:
    static CDeepSeekPlugin& Instance();

    // ITMPlugin
    IPluginItem* GetItem(int index) override;
    void DataRequired() override;
    OptionReturn ShowOptionsDialog(void* hParent) override;
    const wchar_t* GetInfo(PluginInfoIndex index) override;
    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override;
    void OnInitialize(ITrafficMonitor* pApp) override;
    const wchar_t* GetTooltipInfo() override;
    int GetCommandCount() override;
    const wchar_t* GetCommandName(int command_index) override;
    void OnPluginCommand(int command_index, void* hWnd, void* para) override;
    void* GetPluginIcon() override;

    // Used by items / DllMain
    const wchar_t* GetValueText(int kind) const;
    bool IsPeakNow() const;
    void AppendPeriodTooltip(std::wstring& tooltip) const;
    void RequestRefresh();
    void Shutdown(bool process_terminating);

private:
    CDeepSeekPlugin();
    ~CDeepSeekPlugin();

    void EnsureStarted();
    void LoadConfig();
    void SaveConfig();
    void OpenUsagePage();
    void SetAccountSession(const std::wstring& account_token, const std::wstring& device_id);

    static DWORD WINAPI WorkerProc(LPVOID param);
    void WorkerLoop();
    void DoRefresh(std::wstring& last_success_time);

    // Publishes new texts to the lock-free double buffer read by the UI thread.
    void Publish(const std::wstring& today, const std::wstring& cost30,
                 const std::wstring& balance, const std::wstring& tooltip);

    mutable std::mutex m_config_mutex;
    std::wstring m_token;           // manual platform userToken (legacy / fallback)
    std::wstring m_account_token;   // token obtained via browser "sign in with DeepSeek" (x-dsh-auth-token)
    std::wstring m_device_id;       // random device id stored alongside the account login
    int m_interval_minutes = 5;
    std::wstring m_preferred_currency;
    std::vector<int> m_extra_holidays; // from INI "Holidays=YYYY-MM-DD,..." (extends built-in list)

    std::wstring m_config_dir;
    bool m_config_loaded = false;
    ITrafficMonitor* m_app = nullptr;

    HANDLE m_thread = nullptr;
    HANDLE m_stop_event = nullptr;
    HANDLE m_refresh_event = nullptr;
    DWORD m_thread_id = 0;
    std::atomic<bool> m_started{false};
    std::mutex m_start_mutex;

    // Double buffers: the writer fills the inactive slot, then flips m_published.
    wchar_t m_value_today[2][64] = {};
    wchar_t m_value_30d[2][64] = {};
    wchar_t m_value_balance[2][64] = {};
    wchar_t m_tooltip[2][1024] = {};
    std::atomic<int> m_published{0};

    CCostItem m_today_item;
    CCostItem m_cost30_item;
    CCostItem m_balance_item;
    CCostItem m_peak_item;

    HICON m_plugin_icon = nullptr;
    int m_plugin_icon_size = 0;
};

// Token normalization shared with the options dialog (strips whitespace, quotes,
// an optional "Bearer " prefix, or a pasted {"value":"..."} localStorage snippet).
std::wstring NormalizeToken(std::wstring text);
