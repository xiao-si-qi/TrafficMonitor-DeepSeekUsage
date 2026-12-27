#include <winsock2.h>
#include <ws2tcpip.h>
#include "DeepSeekApi.h"
#include "DeepSeekAuth.h"
#include "PeakTime.h"
#include <cstdio>
#include <cmath>
#include <string>

static int g_failed = 0;

static void Check(bool cond, const char* what)
{
    if (!cond)
    {
        ++g_failed;
        std::printf("[FAIL] %s\n", what);
    }
    else
    {
        std::printf("[ ok ] %s\n", what);
    }
}

static bool Near(double a, double b, double eps = 1e-6)
{
    return std::fabs(a - b) < eps;
}

int main(int argc, char** argv)
{
    const char* good =
        "{\"code\":0,\"msg\":\"\",\"data\":{\"biz_code\":0,\"biz_msg\":\"\",\"biz_data\":{\"data\":["
        "{\"currency\":\"CNY\",\"series\":["
        "{\"model\":\"deepseek-chat\",\"buckets\":[{\"time\":1766764800,\"cost\":\"0.12\"},{\"time\":1766851200,\"cost\":\"0.30\"}]},"
        "{\"model\":\"deepseek-reasoner\",\"buckets\":[{\"time\":1766851200,\"cost\":\"1.08\"}]}"
        "]}]}}}";

    {
        dsapi::ParsedCost r = dsapi::ParseCostResponse(good, L"");
        Check(r.ok, "good payload parses");
        Check(r.currency == L"CNY", "currency CNY");
        Check(r.buckets.size() == 3, "3 buckets");
        Check(Near(dsapi::SumCostSince(r.buckets, 1766764800), 1.50), "sum 30d = 1.50");
        Check(Near(dsapi::SumCostSince(r.buckets, 1766851200), 1.38), "sum today = 1.38");
        Check(Near(dsapi::SumCostSince(r.buckets, 1766937600), 0.0), "sum future = 0");
    }
    {
        // numeric costs, millisecond timestamps, USD block
        const char* usd =
            "{\"code\":0,\"data\":{\"biz_code\":0,\"biz_data\":{\"data\":[{\"currency\":\"USD\",\"series\":["
            "{\"model\":\"deepseek-chat\",\"buckets\":[{\"time\":1766851200000,\"cost\":0.25},{\"time\":1766851200000,\"cost\":0.5}]}"
            "]}]}}}";
        dsapi::ParsedCost r = dsapi::ParseCostResponse(usd, L"");
        Check(r.ok && r.currency == L"USD", "USD block + numeric cost");
        Check(r.buckets.size() == 2 && r.buckets[0].first == 1766851200, "ms timestamp normalized");
        Check(Near(dsapi::SumCostSince(r.buckets, 1766851200), 0.75), "numeric cost sum 0.75");
    }
    {
        const char* both =
            "{\"code\":0,\"data\":{\"biz_code\":0,\"biz_data\":{\"data\":["
            "{\"currency\":\"USD\",\"series\":[{\"model\":\"m\",\"buckets\":[{\"time\":1766851200,\"cost\":\"9.99\"}]}]},"
            "{\"currency\":\"CNY\",\"series\":[{\"model\":\"m\",\"buckets\":[{\"time\":1766851200,\"cost\":\"1.00\"}]}]}"
            "]}}}";
        dsapi::ParsedCost r = dsapi::ParseCostResponse(both, L"");
        Check(r.ok && r.currency == L"CNY", "prefers CNY block");
        Check(Near(dsapi::SumCostSince(r.buckets, 0), 1.00), "CNY block cost");
        dsapi::ParsedCost r2 = dsapi::ParseCostResponse(both, L"USD");
        Check(r2.ok && r2.currency == L"USD" && Near(dsapi::SumCostSince(r2.buckets, 0), 9.99), "preferred currency block wins");
    }
    {
        const char* missing = "{\"code\":40002,\"msg\":\"Missing Token\",\"data\":null,\"toast\":{\"content\":\"x\"}}";
        dsapi::ParsedCost r = dsapi::ParseCostResponse(missing, L"");
        Check(!r.ok && r.error.find(L"Token") != std::wstring::npos, "40002 reports token error");
    }
    {
        const char* biz = "{\"code\":0,\"msg\":\"\",\"data\":{\"biz_code\":40003,\"biz_msg\":\"Authorization Failed (invalid token)\",\"biz_data\":{}}}";
        dsapi::ParsedCost r = dsapi::ParseCostResponse(biz, L"");
        Check(!r.ok && r.error.find(L"40003") != std::wstring::npos, "biz_code 40003 reports invalid token");
    }
    {
        const char* empty = "{\"code\":0,\"data\":{\"biz_code\":0,\"biz_data\":{\"data\":[]}}}";
        dsapi::ParsedCost r = dsapi::ParseCostResponse(empty, L"");
        Check(r.ok && r.buckets.empty(), "empty blocks = ok, zero cost");
    }
    {
        dsapi::ParsedCost r = dsapi::ParseCostResponse("not json", L"");
        Check(!r.ok && !r.error.empty(), "bad json reports error");
        dsapi::ParsedCost r2 = dsapi::ParseCostResponse("{\"code\":0,\"data\":{\"biz_data\":{\"data\":[{\"currency\":\"CNY\"}]}}}", L"");
        Check(!r2.ok, "block without series reports error");
    }
    {
        double v = 0;
        Check(dsapi::ParseDecimal("0.12", v) && Near(v, 0.12), "ParseDecimal 0.12");
        Check(dsapi::ParseDecimal(" 1234.5 ", v) && Near(v, 1234.5), "ParseDecimal 1234.5");
        Check(dsapi::ParseDecimal("-0.001", v) && Near(v, -0.001), "ParseDecimal negative");
        Check(!dsapi::ParseDecimal("abc", v), "ParseDecimal rejects junk");
    }

    {
        const char* summary =
            "{\"code\":0,\"msg\":\"\",\"data\":{\"biz_code\":0,\"biz_msg\":\"\",\"biz_data\":{"
            "\"normal_wallets\":[{\"currency\":\"CNY\",\"balance\":\"235.08\",\"token_estimation\":\"78362045\"}],"
            "\"bonus_wallets\":[{\"currency\":\"CNY\",\"balance\":\"0\",\"token_estimation\":\"0\"}],"
            "\"monthly_costs\":[{\"currency\":\"CNY\",\"amount\":\"10.16\"}],"
            "\"monthly_token_usage\":\"40604483\"}}}";
        dsapi::ParsedBalance b = dsapi::ParseSummaryResponse(summary, L"");
        Check(b.ok && b.currency == L"CNY" && Near(b.balance, 235.08), "summary CNY balance 235.08");
    }
    {
        const char* summary =
            "{\"code\":0,\"data\":{\"biz_code\":0,\"biz_data\":{"
            "\"normal_wallets\":[{\"currency\":\"CNY\",\"balance\":\"100.00\"},{\"currency\":\"USD\",\"balance\":5.5}],"
            "\"bonus_wallets\":[{\"currency\":\"CNY\",\"balance\":\"0.08\"},{\"currency\":\"USD\",\"balance\":\"1.25\"}]}}}";
        dsapi::ParsedBalance b = dsapi::ParseSummaryResponse(summary, L"");
        Check(b.ok && b.currency == L"CNY" && Near(b.balance, 100.08), "summary sums normal+bonus wallets");
        dsapi::ParsedBalance b2 = dsapi::ParseSummaryResponse(summary, L"USD");
        Check(b2.ok && b2.currency == L"USD" && Near(b2.balance, 6.75), "summary honors preferred currency");
        dsapi::ParsedBalance b3 = dsapi::ParseSummaryResponse("{\"code\":40003,\"msg\":\"Authorization Failed\",\"data\":null}", L"");
        Check(!b3.ok && b3.error.find(L"40003") != std::wstring::npos, "summary 40003 reports invalid token");
    }

    {
        const char* init_resp =
            "{\"code\":0,\"msg\":\"\",\"data\":{\"biz_code\":0,\"biz_msg\":\"\",\"biz_data\":{"
            "\"authorize_url\":\"https://platform.deepseek.com/dsh/authorize?ctx=abc\",\"authorize_id\":\"aid-123\",\"expires_in\":600}}}";
        dsapi::ParsedAuthInit init = dsapi::ParseAuthInitResponse(init_resp);
        Check(init.ok && init.authorize_id == L"aid-123" && init.expires_in == 600, "auth_init parses");
        Check(init.authorize_url.find(L"https://platform.deepseek.com/dsh/authorize") == 0, "auth_init authorize url");
        dsapi::ParsedAuthInit init_err = dsapi::ParseAuthInitResponse("{\"code\":40002,\"msg\":\"Missing Token\",\"data\":null}");
        Check(!init_err.ok, "auth_init error envelope rejected");
        dsapi::ParsedAuthInit init_bad = dsapi::ParseAuthInitResponse("{\"code\":0,\"data\":{\"biz_code\":0,\"biz_data\":{}}}");
        Check(!init_bad.ok, "auth_init missing fields rejected");
    }
    {
        const char* ex_resp =
            "{\"code\":0,\"msg\":\"\",\"data\":{\"biz_code\":0,\"biz_msg\":\"\",\"biz_data\":{"
            "\"token\":\"tok-abc_123\",\"authorized_url\":\"https://platform.deepseek.com/dsh/authorized\","
            "\"user\":{\"id\":\"u1\",\"email\":\"a@b.c\",\"id_profile\":{\"name\":\"小明\",\"picture\":null}}}}}";
        dsapi::ParsedAuthExchange ex = dsapi::ParseAuthExchangeResponse(ex_resp);
        Check(ex.ok && ex.token == L"tok-abc_123" && ex.user_name == L"小明", "auth_exchange parses token and name");
        dsapi::ParsedAuthExchange ex_bad = dsapi::ParseAuthExchangeResponse("{\"code\":0,\"data\":{\"biz_code\":0,\"biz_data\":{\"user\":null}}}");
        Check(!ex_bad.ok, "auth_exchange missing token rejected");
        dsapi::ParsedAuthExchange ex_biz = dsapi::ParseAuthExchangeResponse("{\"code\":0,\"data\":{\"biz_code\":40003,\"biz_msg\":\"invalid\",\"biz_data\":{}}}");
        Check(!ex_biz.ok, "auth_exchange biz error rejected");
    }

    if (argc > 1 && std::string(argv[1]) == "--auth-init")
    {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        int len = sizeof(addr);
        getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
        const int port = ntohs(addr.sin_port);
        closesocket(s);
        WSACleanup();

        const std::string verifier = "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk";
        const std::string challenge = "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM";
        const std::string redirect_uri = "http://127.0.0.1:" + std::to_string(port) + "/oauth/callback";
        const std::string body = "{\"code_challenge\":\"" + challenge + "\",\"code_challenge_method\":\"S256\","
            "\"state\":\"smoke-test-state\",\"redirect_uri\":\"" + redirect_uri + "\",\"locale\":\"zh_CN\",\"login_source\":\"web\"}";
        dsapi::HttpResponse resp = dsapi::HttpRequest(L"POST", L"platform.deepseek.com", L"/auth-api/v0/dsh/auth_init",
            dsauth::BuildClientHeaders(28800, true), body);
        std::printf("auth-init: transport=%d status=%lu body=%s\n", resp.transport_ok ? 1 : 0, resp.status, resp.body.substr(0, 500).c_str());
        dsapi::ParsedAuthInit init = dsapi::ParseAuthInitResponse(resp.body);
        Check(init.ok, "auth_init returns authorize_url");
        if (init.ok)
        {
            Check(init.authorize_url.find(L"https://platform.deepseek.com/dsh/authorize") == 0, "authorize_url on platform /dsh/authorize");
            std::wprintf(L"authorize_id=%s expires_in=%lld\n", init.authorize_id.c_str(), init.expires_in);
            const std::string cancel_body = "{\"authorize_id\":\"" + std::string(init.authorize_id.begin(), init.authorize_id.end()) +
                "\",\"code_verifier\":\"" + verifier + "\"}";
            dsapi::HttpRequest(L"POST", L"platform.deepseek.com", L"/auth-api/v0/dsh/auth_cancel",
                dsauth::BuildClientHeaders(28800, true), cancel_body);
        }
    }

    {
        auto civil = [](int y, int m, int d, int weekday, int hour, int minute) {
            peaktime::CivilTime t;
            t.year = y; t.month = m; t.day = d; t.weekday = weekday; t.minutes = hour * 60 + minute;
            return t;
        };
        Check(peaktime::IsPeak(civil(2026, 12, 28, 1, 10, 0)), "peak: Mon 10:00");
        Check(peaktime::IsPeak(civil(2026, 12, 28, 1, 9, 0)), "peak: Mon 09:00 inclusive");
        Check(peaktime::IsPeak(civil(2026, 12, 28, 1, 11, 59)), "peak: Mon 11:59");
        Check(!peaktime::IsPeak(civil(2026, 12, 28, 1, 12, 0)), "off-peak: Mon 12:00 exclusive");
        Check(!peaktime::IsPeak(civil(2026, 12, 28, 1, 13, 59)), "off-peak: Mon 13:59");
        Check(peaktime::IsPeak(civil(2026, 12, 28, 1, 14, 0)), "peak: Mon 14:00");
        Check(peaktime::IsPeak(civil(2026, 12, 28, 1, 17, 59)), "peak: Mon 17:59");
        Check(!peaktime::IsPeak(civil(2026, 12, 28, 1, 18, 0)), "off-peak: Mon 18:00 exclusive");
        Check(!peaktime::IsPeak(civil(2026, 12, 26, 6, 10, 0)), "off-peak: Sat 10:00");
        Check(!peaktime::IsPeak(civil(2026, 12, 27, 0, 10, 0)), "off-peak: Sun 10:00");
        Check(!peaktime::IsPeak(civil(2026, 10, 1, 4, 10, 0)), "off-peak: 2026 National Day Thu 10:00");
        Check(!peaktime::IsPeak(civil(2026, 2, 16, 1, 10, 0)), "off-peak: 2026 Spring Festival Mon 10:00");
        Check(!peaktime::IsPeak(civil(2027, 1, 1, 5, 10, 0)), "off-peak: 2027 New Year Fri 10:00");
        Check(!peaktime::IsPeak(civil(2027, 2, 8, 1, 10, 0)), "off-peak: 2027 Spring Festival Mon 10:00");
        Check(!peaktime::IsPeak(civil(2027, 6, 9, 3, 10, 0)), "off-peak: 2027 Dragon Boat Wed 10:00");
        Check(!peaktime::IsPeak(civil(2027, 9, 15, 3, 10, 0)), "off-peak: 2027 Mid-Autumn Wed 10:00");
        Check(!peaktime::IsPeak(civil(2026, 1, 4, 0, 10, 0)), "off-peak: make-up work Sunday 10:00");
        Check(peaktime::IsPeak(civil(2026, 12, 29, 2, 10, 0)), "peak: Tue 10:00 before extra holiday");
        const int extra[] = {20261229};
        Check(!peaktime::IsPeak(civil(2026, 12, 29, 2, 10, 0), extra, 1), "off-peak: extra holiday from INI");
    }

    if (argc > 1 && std::string(argv[1]) == "--live")
    {
        // No token: the platform answers HTTP 200 with {"code":40002,"msg":"Missing Token"}.
        // This verifies TLS / User-Agent / headers from the real plugin code path.
        dsapi::HttpResponse resp = dsapi::HttpGet(L"platform.deepseek.com",
            L"/api/v0/usage/by_api_key/cost?start=1766764800&end=1766851200&tz=28800", L"", 28800);
        std::printf("live: transport_ok=%d status=%lu win32_err=%lu body=%s\n",
            resp.transport_ok ? 1 : 0, resp.status, resp.win32_error, resp.body.substr(0, 160).c_str());
        Check(resp.transport_ok, "live request reaches platform.deepseek.com");
        Check(resp.status == 200, "live HTTP 200");
        dsapi::ParsedCost r = dsapi::ParseCostResponse(resp.body, L"");
        Check(!r.ok, "live empty token is rejected by parser");
    }

    std::printf(g_failed == 0 ? "ALL TESTS PASSED\n" : "%d TEST(S) FAILED\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
