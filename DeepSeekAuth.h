#pragma once
#include <windows.h>
#include <string>

struct OAuthLoginResult {
    bool ok = false;
    std::wstring account_token;
    std::wstring user_name;
    std::wstring device_id; // generated when the input device_id was empty
    std::wstring error;
};

namespace dsauth {

// Platform client headers (the same five x-client-* headers DeepSeek Harness sends).
std::wstring BuildClientHeaders(int tz_offset_seconds, bool json_body);

std::wstring GenerateDeviceId();

// Browser-based "sign in with DeepSeek account" flow (PKCE), same protocol as DeepSeek Harness:
//   1. POST https://platform.deepseek.com/auth-api/v0/dsh/auth_init
//   2. Open authorize_url in the default browser; wait for the redirect to
//      http://127.0.0.1:<port>/oauth/callback?code=...&state=...
//   3. POST /auth-api/v0/dsh/auth_exchange -> long-lived account token
// Blocks the calling thread; set cancel_event to abort. Times out after 5 minutes.
OAuthLoginResult LoginDeepSeekAccount(HANDLE cancel_event, const std::wstring& device_id, int tz_offset_seconds);

} // namespace dsauth
