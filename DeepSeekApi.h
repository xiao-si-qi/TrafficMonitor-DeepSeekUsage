#pragma once
#include <string>
#include <vector>
#include <utility>
#include <cstdint>

namespace dsapi {

struct HttpResponse {
    bool transport_ok = false;
    unsigned long status = 0;
    std::string body;
    unsigned long win32_error = 0;
};

// GET https://<host><path_and_query> with the platform session token.
HttpResponse HttpGet(const std::wstring& host, const std::wstring& path_and_query,
                     const std::wstring& token, int tz_offset_seconds);

// Generic HTTPS request. `headers` is a header block whose lines end with \r\n.
HttpResponse HttpRequest(const wchar_t* method, const std::wstring& host, const std::wstring& path_and_query,
                         const std::wstring& headers, const std::string& body);

// Aborts an in-flight HttpRequest (called on plugin shutdown so the host process can exit promptly).
void CancelActiveRequests();

struct ParsedCost {
    bool ok = false;
    std::wstring currency;
    std::vector<std::pair<int64_t, double>> buckets; // (epoch seconds, cost)
    std::wstring error;
};

// Parses the response of /api/v0/usage/by_api_key/cost.
ParsedCost ParseCostResponse(const std::string& body, const std::wstring& preferred_currency);

struct ParsedBalance {
    bool ok = false;
    double balance = 0.0;
    std::wstring currency;
    std::wstring error;
};

// Parses the response of /api/v0/users/get_user_summary (wallet balance).
ParsedBalance ParseSummaryResponse(const std::string& body, const std::wstring& preferred_currency);

struct ParsedAuthInit {
    bool ok = false;
    std::wstring authorize_url;
    std::wstring authorize_id;
    long long expires_in = 0;
    std::wstring error;
};

// Parses the response of /auth-api/v0/dsh/auth_init.
ParsedAuthInit ParseAuthInitResponse(const std::string& body);

struct ParsedAuthExchange {
    bool ok = false;
    std::wstring token;
    std::wstring user_name;
    std::wstring error;
};

// Parses the response of /auth-api/v0/dsh/auth_exchange.
ParsedAuthExchange ParseAuthExchangeResponse(const std::string& body);

// Sums the cost of all buckets whose time is >= from_epoch.
double SumCostSince(const std::vector<std::pair<int64_t, double>>& buckets, int64_t from_epoch);

bool ParseDecimal(const std::string& text, double& out);

std::wstring Utf8ToWide(const std::string& text);

} // namespace dsapi
