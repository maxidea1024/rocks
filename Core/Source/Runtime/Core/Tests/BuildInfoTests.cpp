#include <Base/Compiler.h>
#include <Core/Build/BuildInfo.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace build_info_tests_file {

// 빌드가 이 시험 실행 파일에 주입한 두 값이 비어 있지 않고 서로 다르며, 부를 때마다 같아야 한다.
TEST(BuildInfo_InjectedValuesAreDistinctAndStable) {
    const BuildFingerprint zero{};
    const BuildFingerprint fingerprint = build::ToolchainFingerprint();
    const BuildFingerprint id = build::ToolBuildId();
    CHECK(fingerprint != zero);
    CHECK(id != zero);
    CHECK(fingerprint != id);
    CHECK(build::ToolchainFingerprint() == fingerprint);
    CHECK(build::ToolBuildId() == id);
}

// 빌드 지문 16진수 왕복(소문자 쓰기, 대소문자 무관 읽기)과 길이·문자 오류다(CH9).
TEST(BuildInfo_FingerprintHexRoundTrip) {
    const BuildFingerprint fingerprint = build::ToolchainFingerprint();
    char hex[BuildFingerprint::HexBytes + 1];
    fingerprint.ToHex(hex);
    auto parsed = BuildFingerprint::ParseHex(StringView(hex, BuildFingerprint::HexBytes));
    REQUIRE(parsed);
    CHECK(parsed.Value() == fingerprint);
    for (usize index = 0; index < BuildFingerprint::HexBytes; ++index) {
        hex[index] = hex[index] >= 'a' && hex[index] <= 'f' ? static_cast<char>(hex[index] - 32)
                                                            : hex[index];
    }

    auto upper = BuildFingerprint::ParseHex(StringView(hex, BuildFingerprint::HexBytes));
    REQUIRE(upper);
    CHECK(upper.Value() == fingerprint);
    CHECK(BuildFingerprint::ParseHex(StringView(hex, BuildFingerprint::HexBytes - 1)).Error() ==
          ErrorCode::InvalidArgument);
    hex[0] = 'x';
    CHECK(BuildFingerprint::ParseHex(StringView(hex, BuildFingerprint::HexBytes)).Error() ==
          ErrorCode::InvalidArgument);
}

// 시험 실행 파일은 Program 타깃이다(Docs/Design/BuildTargets 3.2절 BS2a). 빌드 정보 TU가 타깃
// 종류를 주고 타깃 매크로와 맞는지 static_assert로 확인한다. 에디터 코드는 CompileWithEditor
// Program인 EditorTests 러너(Docs/Design/RocksStrata 6.4절 — 러너 규칙이 ROCKS_TEST_EDITOR_RUNNER를
// 준다)에서만 켜지고, 켜지면 에디터 데이터도 켜진다.
TEST(BuildInfo_CurrentTargetTypeIsProgram) {
    CHECK(build::CurrentTargetType() == build::TargetType::Program);
    CHECK(ROCKS_WITH_SERVER_CODE == 1 && ROCKS_WITH_CLIENT_CODE == 1);
    CHECK(ROCKS_WITH_EDITOR == ROCKS_TEST_EDITOR_RUNNER);
    CHECK(ROCKS_WITH_EDITOR == 0 || ROCKS_WITH_EDITOR_DATA == 1);
}

// 시험 실행 파일의 타깃 규칙은 Sparks 정책을 바꾸지 않는다: 기본은 Release가 아닌 구성에만
// 있다(Docs/Design/SparksRelease.ko.md 6절).
TEST(BuildInfo_ScriptPolicyIsTheDefault) {
    const build::ScriptPolicy policy = build::CurrentScriptPolicy();
    CHECK(policy.eval == !IsReleaseBuild);
    CHECK(policy.externalModules == (IsReleaseBuild ? build::ExternalScriptAccess::None
                                                    : build::ExternalScriptAccess::Unsigned));
}

// 주입한 엔진 버전의 불변식이다. 기대 값(Build/Build.version과 같음)은 빌드 도구 시험이 생성 TU와
// manifest로 확인하므로 여기서는 숫자를 적지 않는다(버전을 올려도 이 시험은 바뀌지 않는다).
TEST(BuildInfo_InjectedEngineVersionIsAVersion) {
    const EngineVersion version = build::CurrentEngineVersion();
    CHECK(!version.IsEmpty());
    CHECK(build::CurrentEngineVersion() == version);

    // 호환 기준은 같은 주·부의 패치 0이고, 현재 엔진은 자기 기준으로 저장한 패키지를 읽는다.
    const EngineVersion baseline = version.CompatibleBaseline();
    CHECK(baseline.majorVersion == version.majorVersion);
    CHECK(baseline.minorVersion == version.minorVersion);
    CHECK(baseline.patchVersion == 0);
    CHECK(baseline <= version);
    CHECK(version.CanLoadPackageCompatibleWith(baseline));
    CHECK(version.CanLoadPackageCompatibleWith(version));

    // 표기는 "주.부.패치"이며 점 두 개로 나뉜 세 10진 수가 칸 값과 같다.
    char text[EngineVersion::TextBytes];
    const usize length = version.ToChars(text);
    CHECK(length >= 5 && length < EngineVersion::TextBytes && text[length] == '\0');
    uint32 parts[3] = {};
    usize part = 0;
    for (usize index = 0; index < length; ++index) {
        if (text[index] == '.') {
            ++part;
            continue;
        }

        REQUIRE(part < 3 && text[index] >= '0' && text[index] <= '9');
        parts[part] = parts[part] * 10u + static_cast<uint32>(text[index] - '0');
    }

    CHECK(part == 2);
    CHECK(parts[0] == version.majorVersion);
    CHECK(parts[1] == version.minorVersion);
    CHECK(parts[2] == version.patchVersion);
}
} // namespace build_info_tests_file
