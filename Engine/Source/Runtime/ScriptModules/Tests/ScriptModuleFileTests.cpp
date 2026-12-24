#include <AssetRuntime/ContentSignature.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <ScriptModules/ScriptModuleFile.h>
#include <ScriptModules/Tests/ScriptModuleTestPublisher.h>
#include <ScriptModules/Tests/ScriptModuleTestScene.h>
#include <TestSupport/Test.h>

// 외부 모듈 파일 열기의 시험이다(Docs/Design/SparksRelease.ko.md 7.3절의 앞 단계): 정책과 서명의
// 조합, 키마다의 권한, 이름마다의 판 하한, 이름 확인, 검증에 실패한 봉투를 낮춰 받지 않기.
using namespace rocks;
using rocks::build::ExternalScriptAccess;
using rocks::test::script_game::TestListModule;
using rocks::test::script_modules::ModuleScene;
using rocks::test::script_modules::Publisher;

namespace script_module_file_tests_file {

namespace {

constexpr uint64 Version = Publisher::Version;

struct Fixture {
    Fixture() noexcept : envelope(scene.allocator) {
        TestListModule modules[] = {TestListModule{"Track"}, TestListModule{"Entry"}};
        modules[1].package = "Mod";
        ready = scene.Load(modules) && scene.Write("Mod") &&
                publisher.Sign(scene.bytes.View(), 1, "Mod", Version, envelope);
    }

    Result<OpenedScriptModule> Open(StringView name, Span<const uint8> bytes,
                                    ExternalScriptAccess access,
                                    const ScriptModuleTrust* trust) noexcept {
        scene.reason.Clear();
        return OpenScriptModuleFile(name, bytes, access, trust, scene.reason);
    }

    bool Refuses(StringView name, Span<const uint8> bytes, ExternalScriptAccess access,
                 const ScriptModuleTrust* trust, ErrorCode error, StringView fragment) noexcept {
        auto opened = Open(name, bytes, access, trust);
        if (!opened && opened.Error() == error && scene.reason.View().Contains(fragment)) {
            return true;
        }

        ::rocks::test::RecordFailure(scene.reason.CString(),
                                     opened ? "opened" : ErrorCodeName(opened.Error()), 0);
        return false;
    }

    ModuleScene scene;
    Publisher publisher;
    Array<uint8> envelope;
    bool ready = false;
};

} // namespace

TEST(ScriptModuleFile_PolicyDecidesWhatOpens) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Span<const uint8> package = fixture.scene.bytes.View();
    const Span<const uint8> envelope = fixture.envelope.View();
    const ScriptModuleTrust* const trust = &fixture.publisher.trust;
    for (const Span<const uint8> bytes : {package, envelope}) {
        CHECK(fixture.Refuses("Mod", bytes, ExternalScriptAccess::None, trust,
                              ErrorCode::PermissionDenied, "without external script modules"));
    }

    CHECK(fixture.Refuses("Mod", package, ExternalScriptAccess::Signed, trust,
                          ErrorCode::PermissionDenied, "is not signed"));
    auto unsignedModule = fixture.Open("Mod", package, ExternalScriptAccess::Unsigned, trust);
    REQUIRE(unsignedModule);
    CHECK(!unsignedModule.Value().isSigned);
    CHECK(unsignedModule.Value().permissions == ScriptPermissions::None);
    CHECK(unsignedModule.Value().contentVersion == 0);
    CHECK(unsignedModule.Value().package->Name() == "Mod");

    for (const ExternalScriptAccess access :
         {ExternalScriptAccess::Signed, ExternalScriptAccess::Unsigned}) {
        auto opened = fixture.Open("Mod", envelope, access, trust);
        REQUIRE(opened);
        CHECK(opened.Value().isSigned);
        CHECK(opened.Value().permissions == ScriptPermissions::Storage);
        CHECK(opened.Value().contentVersion == Version);
        CHECK(opened.Value().package->Program().ModuleCount() == 1);
        CHECK(opened.Value().package->Dependencies().Size() == 1);
        // 서명한 파일은 신뢰 키 없이 열지 않는다.
        CHECK(fixture.Refuses("Mod", envelope, access, nullptr, ErrorCode::InvalidArgument,
                              "no trusted module keys"));
    }
}

// 다른 키의 권한이 섞이지 않는다. 이름과 판 하한은 봉투의 서명 범위에서 본다.
TEST(ScriptModuleFile_KeysNamesAndVersions) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Span<const uint8> package = fixture.scene.bytes.View();
    const ScriptModuleTrust& trust = fixture.publisher.trust;
    Array<uint8> signedBytes(fixture.scene.allocator);
    REQUIRE(fixture.publisher.Sign(package, 0, "Mod", Version, signedBytes));
    auto first = fixture.Open("Mod", signedBytes.View(), ExternalScriptAccess::Signed, &trust);
    REQUIRE(first);
    CHECK(first.Value().permissions == ScriptPermissions::None);

    REQUIRE(fixture.publisher.Sign(package, 1, "Mod", Version - 1, signedBytes));
    CHECK(fixture.Refuses("Mod", signedBytes.View(), ExternalScriptAccess::Unsigned, &trust,
                          ErrorCode::AuthenticationFailed, "ContentVersion"));
    // 하한이 없는 이름은 0부터 받는다. 여기서는 꾸러미의 이름이 달라서 거부한다.
    REQUIRE(fixture.publisher.Sign(package, 1, "Racing", 0, signedBytes));
    CHECK(fixture.Refuses("Racing", signedBytes.View(), ExternalScriptAccess::Signed, &trust,
                          ErrorCode::InvalidArgument, "contains the module 'Mod', not 'Racing'"));
    CHECK(fixture.Refuses("Racing", fixture.envelope.View(), ExternalScriptAccess::Signed, &trust,
                          ErrorCode::AuthenticationFailed, "Scope"));

    ScriptModuleTrust other = trust;
    other.channel = "beta";
    CHECK(fixture.Refuses("Mod", fixture.envelope.View(), ExternalScriptAccess::Signed, &other,
                          ErrorCode::AuthenticationFailed, "Scope"));
    other.channel = "no spaces";
    CHECK(fixture.Refuses("Mod", fixture.envelope.View(), ExternalScriptAccess::Signed, &other,
                          ErrorCode::InvalidArgument, "channel"));
    other = trust;
    other.keys = {};
    CHECK(!fixture.Open("Mod", fixture.envelope.View(), ExternalScriptAccess::Signed, &other));
}

// 봉투의 서명이 틀리면 서명 없는 모듈을 받는 실행 파일도 받지 않는다. 형식을 모르는 파일과 잘못된
// 이름도 거부한다.
TEST(ScriptModuleFile_RefusesDamageAndNames) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const ScriptModuleTrust* const trust = &fixture.publisher.trust;
    Array<uint8>& envelope = fixture.envelope;
    for (usize at = 0; at < envelope.Size(); ++at) {
        envelope[at] = static_cast<uint8>(envelope[at] ^ 0x10);
        CHECK(!fixture.Open("Mod", envelope.View(), ExternalScriptAccess::Unsigned, trust));
        envelope[at] = static_cast<uint8>(envelope[at] ^ 0x10);
    }

    for (usize size = 0; size < envelope.Size(); ++size) {
        CHECK(!fixture.Open("Mod", envelope.View().Slice(0, size), ExternalScriptAccess::Unsigned,
                            trust));
    }

    const uint8 text[] = {'n', 'o', 't', ' ', 'a', ' ', 'm', 'o', 'd'};
    CHECK(fixture.Refuses("Mod", text, ExternalScriptAccess::Unsigned, trust,
                          ErrorCode::CorruptData, "not a script module"));
    CHECK(fixture.Refuses("Mod", {}, ExternalScriptAccess::Unsigned, trust, ErrorCode::CorruptData,
                          "not a script module"));
    for (const StringView name : {StringView(), StringView("mod"), StringView("Mod.1")}) {
        CHECK(fixture.Refuses(name, fixture.scene.bytes.View(), ExternalScriptAccess::Unsigned,
                              trust, ErrorCode::InvalidArgument, "is not a script module name"));
    }

    CHECK(fixture.Refuses("Other", fixture.scene.bytes.View(), ExternalScriptAccess::Unsigned,
                          trust, ErrorCode::InvalidArgument, "contains the module 'Mod'"));
}

} // namespace script_module_file_tests_file
