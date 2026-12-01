#include <TestSupport/Test.h>
#include <Core/App/OpenUrl.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/LaunchUrl.h>

namespace rocks::test {

namespace url_policy_tests_file {

TEST(UrlPolicy_AllowsDefaultSchemesIgnoringCase) {
    SystemAllocator allocator;
    const UrlPolicy policy(allocator);
    CHECK(policy.SchemeCount() == 3);
    CHECK(policy.Check("https://example.com/a?b=1#c") == UrlVerdict::Allowed);
    CHECK(policy.Check("http://example.com") == UrlVerdict::Allowed);
    CHECK(policy.Check("HTTPS://Example.com/") == UrlVerdict::Allowed);
    CHECK(policy.Check("mailto:someone@example.com") == UrlVerdict::Allowed);
    CHECK(policy.Check("https://example.com/%EB%8C%80") == UrlVerdict::Allowed);
}

TEST(UrlPolicy_RefusesOtherSchemesAndPaths) {
    SystemAllocator allocator;
    const UrlPolicy policy(allocator);
    CHECK(policy.Check("file:///C:/Windows/System32/calc.exe") == UrlVerdict::SchemeNotAllowed);
    CHECK(policy.Check("javascript:alert(1)") == UrlVerdict::SchemeNotAllowed);
    CHECK(policy.Check("ms-settings:privacy") == UrlVerdict::SchemeNotAllowed);
    CHECK(policy.Check("C:/Windows/notepad.exe") == UrlVerdict::DriveLetter);
    CHECK(policy.Check("C:\\Windows\\notepad.exe") == UrlVerdict::Malformed);
    CHECK(policy.Check("docs/readme.html") == UrlVerdict::NoScheme);
    CHECK(policy.Check("//example.com/a") == UrlVerdict::NoScheme);
    CHECK(policy.Check("") == UrlVerdict::Empty);
}

TEST(UrlPolicy_RefusesMalformedText) {
    SystemAllocator allocator;
    const UrlPolicy policy(allocator);
    // 앞뒤 공백은 자르지 않는다.
    CHECK(policy.Check(" https://example.com") == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com ") == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com/a b") == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com/\"x") == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com/\x01") == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com/\x7F") == UrlVerdict::Malformed);
    CHECK(policy.Check(StringView("https://example.com/\0x", 21)) == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com/%zz") == UrlVerdict::Malformed);
    // 방향 제어(U+202E)·비ASCII 글자는 percent-encoding해야 한다.
    CHECK(policy.Check("https://example.com/\xE2\x80\xAEgpj.exe") == UrlVerdict::Malformed);
    CHECK(policy.Check("https://example.com/\xEB\x8C\x80") == UrlVerdict::Malformed);
}

TEST(UrlPolicy_LimitsLength) {
    SystemAllocator allocator;
    const UrlPolicy policy(allocator);
    String url(allocator);
    REQUIRE(url.TryAssign("https://example.com/"));
    while (url.View().ByteCount() < UrlPolicy::MaxUrlBytes) {
        REQUIRE(url.TryAppend("a"));
    }

    CHECK(policy.Check(url.View()) == UrlVerdict::Allowed);
    REQUIRE(url.TryAppend("a"));
    CHECK(policy.Check(url.View()) == UrlVerdict::TooLong);
}

TEST(UrlPolicy_AppChangesSchemes) {
    SystemAllocator allocator;
    UrlPolicy policy(allocator);
    REQUIRE(policy.AllowScheme("steam"));
    REQUIRE(policy.AllowScheme("STEAM"));
    CHECK(policy.SchemeCount() == 4);
    CHECK(policy.Check("steam://store/123") == UrlVerdict::Allowed);
    CHECK(policy.DisallowScheme("MailTo"));
    CHECK(!policy.DisallowScheme("mailto"));
    CHECK(policy.Check("mailto:a@example.com") == UrlVerdict::SchemeNotAllowed);
    CHECK(policy.AllowScheme("").Error() == ErrorCode::InvalidArgument);
    CHECK(policy.AllowScheme("c").Error() == ErrorCode::InvalidArgument);
    CHECK(policy.AllowScheme("1http").Error() == ErrorCode::InvalidArgument);
    CHECK(policy.AllowScheme("my scheme").Error() == ErrorCode::InvalidArgument);
    CHECK(policy.AllowScheme("x-app+v1.2"));
    CHECK(StringView(UrlVerdictName(UrlVerdict::SchemeNotAllowed)) == "SchemeNotAllowed");
}

TEST(UrlPolicy_OpenUrlRefusesWithoutLaunching) {
    SystemAllocator allocator;
    const UrlPolicy policy(allocator);
    // 정책 거부는 플랫폼에 가지 않는다(브라우저·셸을 띄우지 않는다).
    // 정책이 잘못 통과시켜도 아무것도 실행되지 않는 주소를 쓴다.
    CHECK(OpenUrl(policy, "file:///rocks-url-policy-test-missing").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(OpenUrl(policy, "rocks-test-scheme:nothing").Error() == ErrorCode::InvalidArgument);
    CHECK(OpenUrl(policy, "").Error() == ErrorCode::InvalidArgument);
}

TEST(UrlPolicy_LaunchUrlRejectsUnsafeInputBeforeTheShell) {
    platform::UrlLaunchReport report;
    report.route = platform::UrlLaunchReport::Route::Shell;
    CHECK(platform::LaunchUrl(nullptr, 0, report).code == platform::FileCode::InvalidArgument);
    CHECK(report.route == platform::UrlLaunchReport::Route::None);
    const char quoted[] = "https://example.com/\"-x";
    CHECK(platform::LaunchUrl(quoted, sizeof(quoted) - 1, report).code ==
          platform::FileCode::InvalidArgument);
    const char nul[] = {'h', 't', 't', 'p', ':', '/', '/', 'a', '\0', 'b'};
    CHECK(platform::LaunchUrl(nul, sizeof(nul), report).code ==
          platform::FileCode::InvalidArgument);
    // 공백·백슬래시·제어 문자는 명령줄 인자를 나누거나 따옴표를 escape하므로 거부한다.
    const char* const unsafe[] = {"https://a.example/b c", "https://a.example/b\\",
                                  "https://a.example/\t"};
    for (const char* text : unsafe) {
        usize length = 0;
        while (text[length] != '\0') {
            ++length;
        }

        CHECK(platform::LaunchUrl(text, length, report).code ==
              platform::FileCode::InvalidArgument);
    }

    CHECK(report.browserStep == platform::UrlLaunchReport::BrowserStep::None);
}

} // namespace url_policy_tests_file
} // namespace rocks::test
