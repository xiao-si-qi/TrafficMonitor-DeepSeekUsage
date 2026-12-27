#pragma once
#include <cstddef>

// DeepSeek API 峰谷时段判定。
// 官方规则（https://api-docs.deepseek.com/zh-cn/quick_start/pricing）：
//   北京时间周一至周五（不含中国法定节假日）09:00-12:00、14:00-18:00 为高峰时段（峰时）；
//   其余时段，包括周末及中国法定节假日全天，均为空闲时段（谷时，价格为峰时的一半）。
namespace peaktime {

struct CivilTime {
    int year = 0;
    int month = 0;
    int day = 0;
    int weekday = 0; // 0 = 周日 ... 6 = 周六（北京时间）
    int minutes = 0; // 当天经过的分钟数（北京时间）
};

inline constexpr int kPeakWindows[2][2] = {
    {9 * 60, 12 * 60},
    {14 * 60, 18 * 60},
};

// 国务院办公厅 2026 年、2027 年部分节假日安排中的放假日期（节假日全天按谷时计）。
inline constexpr int kBuiltinHolidays[] = {
    // 2026 年
    20260101, 20260102, 20260103,
    20260215, 20260216, 20260217, 20260218, 20260219, 20260220, 20260221, 20260222, 20260223,
    20260404, 20260405, 20260406,
    20260501, 20260502, 20260503, 20260504, 20260505,
    20260619, 20260620, 20260621,
    20260925, 20260926, 20260927,
    20261001, 20261002, 20261003, 20261004, 20261005, 20261006, 20261007,
    // 2027 年
    20270101, 20270102, 20270103,
    20270205, 20270206, 20270207, 20270208, 20270209, 20270210, 20270211, 20270212, 20270213,
    20270403, 20270404, 20270405,
    20270501, 20270502, 20270503, 20270504, 20270505,
    20270609,
    20270915,
    20271001, 20271002, 20271003, 20271004, 20271005, 20271006, 20271007,
};

inline int DateKey(const CivilTime& t)
{
    return t.year * 10000 + t.month * 100 + t.day;
}

// extra_holidays: 额外追加的节假日日期（YYYYMMDD 形式的整数）。
inline bool IsPeak(const CivilTime& t, const int* extra_holidays = nullptr, size_t extra_count = 0)
{
    if (t.weekday == 0 || t.weekday == 6)
        return false;
    bool in_window = false;
    for (const auto& window : kPeakWindows)
    {
        if (t.minutes >= window[0] && t.minutes < window[1])
        {
            in_window = true;
            break;
        }
    }
    if (!in_window)
        return false;
    const int key = DateKey(t);
    for (const int holiday : kBuiltinHolidays)
    {
        if (holiday == key)
            return false;
    }
    for (size_t i = 0; i < extra_count; ++i)
    {
        if (extra_holidays[i] == key)
            return false;
    }
    return true;
}

} // namespace peaktime
