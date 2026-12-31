#include "../Private/AssetImportCompanionPath.h"
#include "AssetDatabaseTestSupport.h"
#include "AssetImportSceneTestSupport.h"
#include "AssetImportTestSupport.h"
#include "AssetIndexCompare.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// 임포트가 함께 만드는 독립 에셋(AssetImportContext::CreateCompanion) 시험이다(Docs/Design/Font
// 14.3절): 임포트 기록과 묶이지 않음, 빈 이름 찾기, SkipExisting, 거부, 저장 실패의 되돌리기,
// 묶음, 할당 실패.
using namespace rocks;
namespace asset_import_companion_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::import_test;
using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

namespace {

// Tags hook: failTagsOn번째 호출이 Busy다(0이면 끔). 저장 하나에 한 번 부른다.
uint32 tagCalls = 0;
uint32 failTagsOn = 0;

Result<void> CountingTags(const AssetTypeHookContext&, AssetTagSink& sink) noexcept {
    ++tagCalls;
    if (failTagsOn != 0 && tagCalls == failTagsOn) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return sink.Add("Kind", "Imported");
}

// 원본 하나(RockSource)를 되풀이해 임포트하는 장면이다.
struct CompanionScene {
    CompanionScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : env(env), scene(env, sources, tag), source(scene.Absolute(env.allocator, RockSource)),
          diagnostics(env.allocator), warnings(env.allocator) {
    }

    // path에 임포트한다. result는 매번 새로 채운다.
    Result<void> Import(AssetService& service, StringView path, AssetImportResult& result,
                        Span<const StringView> reserved = {}) noexcept {
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, source.View()}};
        warnings.Clear();
        failure = AssetDiagnostic{};
        return service.Import(scene.lock, path, inputs, {}, {}, diagnostics, result, &warnings,
                              &failure, {}, reserved);
    }

    // 임포트하고 첫 독립 에셋의 경로가 expected인지다.
    bool Makes(AssetService& service, StringView path, StringView expected,
               Span<const StringView> reserved = {}) noexcept {
        AssetImportResult result(env.allocator);
        return Import(service, path, result, reserved) && result.companions.Size() == 1 &&
               result.companions[0].path.View() == expected;
    }

    AssetEnv& env;
    ImportScene scene;
    String source;
    TextDiagnostics diagnostics;
    Array<EditorWarning> warnings;
    AssetDiagnostic failure;
};

bool DependsOn(const PackageContents& contents, PackageDependencyKind kind, AssetId id) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.kind == kind && entry.asset == id) {
            return true;
        }
    }

    return false;
}

} // namespace

// 독립 에셋에는 임포트 기록도 ImportOwner 의존도 없고, 주 출력의 기록에도 나오지 않는다. 재임포트는
// 독립 에셋을 만들지도 고치지도 않으며 고아 경고도 없다. 다른 에셋을 가리키게 고치면 주 출력을
// 따로 지울 수 있고, 독립 에셋을 지운 뒤 재임포트해도 되살아나지 않는다.
TEST(AssetImportCompanion_IsIndependent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-independent");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready && scene.PutSource(RockSource, "value=5\ncompanion=_Font"));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const usize open = service.Packages().Count();
    AssetImportResult result(env.allocator);
    REQUIRE(at.Import(service, "/Game/Rock", result));
    REQUIRE(result.companions.Size() == 1);
    const AssetId companion = result.companions[0].id;
    CHECK(result.outputs.IsEmpty() && result.edited.IsEmpty() && at.warnings.IsEmpty() &&
          result.companions[0].key.View() == "_Font" &&
          result.companions[0].path.View() == "/Game/Rock_Font" && !companion.IsNull() &&
          companion != result.id && service.Packages().Count() == open);

    auto main = ReadFile(env, scene, "Content/Rock.rasset");
    REQUIRE(main);
    auto owned = ReadImportRecord(env.allocator, result.id, main.Value().importRecord);
    REQUIRE(owned);
    CHECK(owned.Value().outputs.Size() == 1);
    auto made = ReadFile(env, scene, "Content/Rock_Font.rasset");
    REQUIRE(made);
    CHECK(made.Value().header.assetId == companion && made.Value().importRecord.IsEmpty() &&
          DependsOn(made.Value(), PackageDependencyKind::Hard, result.id) &&
          !DependsOn(made.Value(), PackageDependencyKind::ImportOwner, result.id));
    CHECK(Matches(env, scene, service.Index()));

    // 재임포트.
    REQUIRE(scene.PutSource(RockSource, "value=9\ncompanion=_Font"));
    const usize files = PackageFiles(scene);
    AssetImportResult again(env.allocator);
    REQUIRE(
        service.Reimport(scene.lock, "/Game/Rock", {}, {}, at.diagnostics, again, &at.warnings));
    CHECK(again.companions.IsEmpty() && at.warnings.IsEmpty() && PackageFiles(scene) == files);
    REQUIRE(service.Packages().Open(companion));
    CHECK(Representative(service.Packages(), companion)->value == 5);
    REQUIRE(service.Packages().Close(companion));

    // 가리키는 동안은 주 출력을 지울 수 없고, 다른 것을 가리키면 지울 수 있다.
    AssetDeleteResult deleted(env.allocator);
    CHECK(!service.Delete(scene.lock, "/Game/Rock", false, deleted));
    Assignments leaf(env.allocator);
    leaf.Add("hard=/Game/Leaf");
    REQUIRE(service.Set(scene.lock, "/Game/Rock_Font", leaf.list.View(), false, at.diagnostics));
    REQUIRE(service.Delete(scene.lock, "/Game/Rock", false, deleted));
    CHECK(scene.files.Has("Content/Rock_Font.rasset") && Matches(env, scene, service.Index()));

    // 지운 독립 에셋은 재임포트로 되살아나지 않는다.
    REQUIRE(at.Import(service, "/Game/Stone", result));
    REQUIRE(service.Delete(scene.lock, "/Game/Stone_Font", false, deleted));
    REQUIRE(service.Reimport(scene.lock, "/Game/Stone", {}, {}, at.diagnostics, again));
    CHECK(!scene.files.Has("Content/Stone_Font.rasset"));
}

// 이름이 차 있으면 다음 번호를 쓴다. 색인, 저장하지 않은 새 패키지, 디스크에만 있는 파일, 별칭,
// 호스트가 비워 둔 경로를 모두 찬 것으로 본다. SkipExisting이면 만들지 않고 성공한다.
TEST(AssetImportCompanion_FindsFreeName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-name");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready && scene.PutSource(RockSource, "value=1\ncompanion=_Font"));
    {
        StringBuilder<256> aliases(env.allocator);
        REQUIRE(aliases.TryAppendFormat("{{\"version\": 1, \"aliases\": [{{\"path\": "
                                        "\"/Game/Alias_Font\", \"asset\": \"{}\", \"created\": "
                                        "\"2026-11-22T00:00:00Z\", \"days\": 30}}]}}",
                                        FixedId(LeafId)) &&
                scene.files.AddFile("Config/AssetAliases.json", Bytes(aliases.View())));
    }

    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    CHECK(at.Makes(service, "/Game/Alias", "/Game/Alias_Font1"));

    // 색인(대소문자를 가리지 않는다).
    REQUIRE(service.New(scene.lock, "TestAsset", "/Game/indexed_FONT", {}, at.diagnostics));
    REQUIRE(service.New(scene.lock, "TestAsset", "/Game/Indexed_Font1", {}, at.diagnostics));
    CHECK(at.Makes(service, "/Game/Indexed", "/Game/Indexed_Font2"));

    // 저장하지 않은 새 패키지.
    auto unsaved = ParseLogicalPath(env.allocator, "/Game/Unsaved_Font");
    REQUIRE(unsaved);
    REQUIRE(service.Packages().Create(unsaved.Value(), IdOf<TestAsset>(), FixedId(0xf79)));
    CHECK(at.Makes(service, "/Game/Unsaved", "/Game/Unsaved_Font1"));
    REQUIRE(service.Packages().Close(FixedId(0xf79)));

    // 호스트가 비워 둔 경로.
    auto first = ParseLogicalPath(env.allocator, "/Game/Batch_Font");
    auto second = ParseLogicalPath(env.allocator, "/Game/Batch_Font1");
    REQUIRE(first && second);
    const StringView reserved[] = {first.Value().Key(), second.Value().Key()};
    CHECK(at.Makes(service, "/Game/Batch", "/Game/Batch_Font2", reserved));

    // 이름이 차 있으면 만들지 않고 성공한다. 비었으면 만든다.
    REQUIRE(scene.PutSource(RockSource, "value=1\ncompanion=_Font::skip"));
    AssetImportResult result(env.allocator);
    REQUIRE(service.New(scene.lock, "TestAsset", "/Game/Skip_Font", {}, at.diagnostics));
    REQUIRE(at.Import(service, "/Game/Skip", result));
    CHECK(result.companions.IsEmpty() && scene.test.lastSkippedCompanions == 1 &&
          !scene.files.Has("Content/Skip_Font1.rasset"));
    CHECK(at.Makes(service, "/Game/Fresh", "/Game/Fresh_Font") &&
          scene.test.lastSkippedCompanions == 0);
    CHECK(Matches(env, scene, service.Index()));

    // 디스크에만 있는 파일(색인은 모른다).
    REQUIRE(scene.PutSource(RockSource, "value=1\ncompanion=_Font") &&
            scene.files.AddFile("Content/Disk_Font.rasset", Bytes("not a package")));
    CHECK(at.Makes(service, "/Game/Disk", "/Game/Disk_Font1"));
}

// 이름의 구성 요소 상한(64 byte)을 넘으면 주 출력 이름 쪽을 code point 경계에서 줄인다. 번호가
// 붙는 이름은 번호 자리까지 줄인다.
TEST(AssetImportCompanion_ShortensLongName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-long");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready && scene.PutSource(RockSource, "value=1\ncompanion=_Font"));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const auto path = [&](StringView piece, usize count, StringView tail) noexcept {
        String out(env.allocator);
        CHECK(out.TryAppend("/Game/"));
        for (usize index = 0; index < count; ++index) {
            CHECK(out.TryAppend(piece));
        }

        CHECK(out.TryAppend(tail));
        return out;
    };

    // 64 - `_Font` = 59, 번호 자리(8)까지면 51이다.
    CHECK(at.Makes(service, path("A", 64, {}).View(), path("A", 59, "_Font").View()));
    CHECK(at.Makes(service, path("A", 63, {}).View(), path("A", 51, "_Font1").View()));
    CHECK(at.Makes(service, path("A", 62, {}).View(), path("A", 51, "_Font2").View()));
    constexpr StringView ThreeByteLetter = "\xEA\xB8\x80"; // U+AE00 HANGUL
    // 세 byte 글자 21개(63 byte)는 59 안에서 19개다.
    CHECK(at.Makes(service, path(ThreeByteLetter, 21, {}).View(),
                   path(ThreeByteLetter, 19, "_Font").View()));
    CHECK(Matches(env, scene, service.Index()));
}

// 깊은 폴더에서는 번호 자리가 없어도 첫 이름이 들어가면 쓴다. 파일을 만들지 않고 이름만 본다.
TEST(AssetImportCompanion_DeepDirectory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    // 폴더가 242 byte라 이름 자리가 13 byte다: `A_Font`는 들어가고 번호 자리(8)는 없다.
    String main(env.allocator);
    REQUIRE(main.TryAppend("/Game"));
    for (const usize length : {64, 64, 64, 41}) {
        REQUIRE(main.TryAppend("/"));
        for (usize index = 0; index < length; ++index) {
            REQUIRE(main.TryAppend("D"));
        }
    }

    REQUIRE(main.ByteCount() == 242 && main.TryAppend("/A"));
    bool taken = false;
    asset_database_detail::CompanionPathOptions options;
    options.suffix = "_Font";
    options.check.state = &taken;
    options.check.isFree = [](void* state, const LogicalPath&, AssetDiagnostic*) noexcept {
        return *static_cast<bool*>(state) ? Result<void>::Failure(ErrorCode::AlreadyExists)
                                          : Result<void>::Success();
    };
    AssetDiagnostic failure;
    const auto find = [&]() noexcept {
        return asset_database_detail::FindCompanionPath(env.allocator, main.View(), options,
                                                        failure);
    };
    auto free = find();
    REQUIRE(free && free.Value().HasValue());
    CHECK(free.Value().Value().Name() == "A_Font" && failure.code == AssetDiagnosticCode::None);

    // 차 있으면 번호를 붙일 자리가 없다. 다른 이름을 찾지 않으면 만들지 않을 뿐이다.
    taken = true;
    auto full = find();
    CHECK(!full && full.Error() == ErrorCode::InvalidArgument &&
          failure.code == AssetDiagnosticCode::InvalidPath);
    options.unique = false;
    auto skipped = find();
    CHECK(skipped && !skipped.Value().HasValue() && failure.code == AssetDiagnosticCode::None);
}

// 거부는 아무것도 남기지 않는다(모르는 타입 말고는 InvalidArgument): 주 출력 전, 재임포트, suffix
// 규칙, 타입, 상한.
TEST(AssetImportCompanion_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-refuse");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const usize files = PackageFiles(scene);
    const usize open = service.Packages().Count();
    for (const StringView text : {
             StringView("value=1\ncompanionfirst=1\ncompanion=_Font"),
             StringView("value=1\ncompanion=:TestAsset"),
             StringView("value=1\ncompanion=.Font"),
             StringView("value=1\ncompanion=_Font:Asset"),
             StringView("value=1\ncompanion=_Font:TestPart"),
             StringView("value=1\ncompanion=_A,_B,_C,_D,_E,_F,_G,_H,_I"),
         }) {
        REQUIRE(scene.PutSource(RockSource, text));
        AssetImportResult result(env.allocator);
        auto imported = at.Import(service, "/Game/Rock", result);
        CHECK(!imported && imported.Error() == ErrorCode::InvalidArgument &&
              scene.test.lastCompanionError == ErrorCode::InvalidArgument &&
              result.companions.IsEmpty() && PackageFiles(scene) == files &&
              service.Packages().Count() == open);
    }

    // 등록하지 않은 타입은 Output과 같이 NotFound다.
    REQUIRE(scene.PutSource(RockSource, "value=1\ncompanion=_Font:Unknown"));
    AssetImportResult unknown(env.allocator);
    auto missing = at.Import(service, "/Game/Rock", unknown);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound &&
          at.failure.code == AssetDiagnosticCode::TypeMismatch && PackageFiles(scene) == files &&
          service.Packages().Count() == open);

    // 상한까지는 만든다.
    REQUIRE(scene.PutSource(RockSource, "value=1\ncompanion=_A,_B,_C,_D,_E,_F,_G,_H"));
    AssetImportResult full(env.allocator);
    REQUIRE(at.Import(service, "/Game/Full", full));
    CHECK(full.companions.Size() == MaxImporterCompanions);

    // 재임포트.
    REQUIRE(scene.PutSource(RockSource, "value=2\ncompanionalways=1\ncompanion=_Again"));
    AssetImportResult again(env.allocator);
    auto reimported =
        service.Reimport(scene.lock, "/Game/Full", {}, {}, at.diagnostics, again, &at.warnings);
    CHECK(!reimported && reimported.Error() == ErrorCode::InvalidArgument &&
          scene.test.lastCompanionError == ErrorCode::InvalidArgument &&
          !scene.files.Has("Content/Full_Again.rasset") && Matches(env, scene, service.Index()));
}

// 저장은 추가 출력 → 주 출력 → 독립 에셋(만든 순서)이고, 어느 저장이 실패해도 이번에 쓴 새 파일을
// 모두 지운다.
TEST(AssetImportCompanion_SaveFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-save");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready && scene.PutSource(RockSource, "value=1\noutputs=extra\ncompanion=_A,_B"));
    auto registration =
        scene.hooks.Register(IdOf<TestAsset>(), AssetTypeHooks{&CountingTags, nullptr, nullptr});
    REQUIRE(registration);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const usize files = PackageFiles(scene);
    const usize open = service.Packages().Count();
    AssetImportResult result(env.allocator);
    constexpr uint32 Saves = 4;
    for (uint32 stage = 1; stage <= Saves; ++stage) {
        tagCalls = 0;
        failTagsOn = stage;
        auto imported = at.Import(service, "/Game/Rock", result);
        failTagsOn = 0;
        CHECK(!imported && imported.Error() == ErrorCode::Busy && at.warnings.IsEmpty() &&
              tagCalls == stage && PackageFiles(scene) == files &&
              service.Packages().Count() == open && result.companions.IsEmpty() &&
              Matches(env, scene, service.Index()));
    }

    tagCalls = 0;
    REQUIRE(at.Import(service, "/Game/Rock", result));
    CHECK(tagCalls == Saves && result.companions.Size() == 2);
}

// 묶음의 구성원마다 자기 독립 에셋을 만든다. 뒤 구성원의 주 출력 자리는 비켜 간다.
TEST(AssetImportCompanion_Group) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-group");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready && scene.PutSource(RockSource, "value=1\ncompanion=_Font"));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, at.source.View()}};
    AssetImportGroupMember members[2];
    members[0].path = "/Game/Rock";
    members[0].sources = inputs;
    members[1].path = "/Game/Rock_Font";
    members[1].sources = inputs;
    AssetImportResult results[] = {AssetImportResult(env.allocator),
                                   AssetImportResult(env.allocator)};
    REQUIRE(service.ImportGroup(scene.lock, members, at.diagnostics, results));
    REQUIRE(results[0].companions.Size() == 1 && results[1].companions.Size() == 1);
    CHECK(results[1].path.View() == "/Game/Rock_Font" &&
          results[0].companions[0].path.View() == "/Game/Rock_Font1" &&
          results[1].companions[0].path.View() == "/Game/Rock_Font_Font" &&
          Matches(env, scene, service.Index()));
}

// 모든 할당 실패가 OutOfMemory이고 파일·색인·열린 패키지가 그대로다(GC 표와 성공 뒤 닫기 실패는
// 삼킨 성공이다).
TEST(AssetImportCompanion_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CompanionScene at(env, sources, "companion-oom");
    ImportScene& scene = at.scene;
    REQUIRE(scene.ready && scene.PutSource(RockSource, "value=1\ncompanion=_Font"));
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        // 첫 이름이 차 있어 번호까지 찾는다.
        auto taken = ParseLogicalPath(env.allocator, "/Game/Rock_Font");
        REQUIRE(taken);
        REQUIRE(service.Packages().Create(taken.Value(), IdOf<TestAsset>(), FixedId(0xf7a)));
        const usize open = service.Packages().Count();
        const usize files = PackageFiles(scene);
        AssetImportResult result(failing);
        failing.FailOnAttempt(attempt);
        auto imported = at.Import(service, "/Game/Rock", result);
        const bool failed = failing.Failed();
        const uint32 tag = failing.FailedTag();
        failing.DisableFailure();
        if (!failed || imported) {
            REQUIRE(imported);
            CHECK(result.companions.Size() == 1 && scene.files.Has("Content/Rock.rasset") &&
                  scene.files.Has("Content/Rock_Font1.rasset") &&
                  Matches(env, scene, service.Index()));
            if (!failed) {
                CHECK(service.Packages().Count() == open);
                break;
            }

            CHECK(tag == GcReferenceTableTag || service.Packages().Count() > open);
            scene.files.Remove("Content/Rock.rasset");
            scene.files.Remove("Content/Rock_Font1.rasset");
            continue;
        }

        CHECK(imported.Error() == ErrorCode::OutOfMemory && result.companions.IsEmpty());
        CHECK(PackageFiles(scene) == files && service.Packages().Count() == open &&
              Matches(env, scene, service.Index()));
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_import_companion_tests_file
