#include "AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Text/StringBuilder.h>

// id 지정 임포트 시험이다(Docs/Design/AssetSystem 7.1절 22 A2g): 지정 id로 주·추가 출력 만들기,
// 지정하지 않은 출력은 새 id, 재임포트가 id 유지, 옛 id를 가리키던 참조자·별칭이 다시 이어짐, 모든
// 거부(점유·항목 규칙·만들지 않은 키·재임포트·디스크 파일·별칭), 옛 판 파일, 묶음, 할당 실패.
using namespace rocks;
namespace asset_import_fixed_id_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::import_test;
using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

namespace {

// 시험에서 고른 지정 id다(MakeSources의 id와 겹치지 않는다).
constexpr uint64 ExtraId = 0xA201;
constexpr uint64 FreshId = 0xA300;
// 할당 실패 시험의 저장하지 않은 새 패키지 id다.
constexpr uint64 PendingId = 0xf78;

// 패키지를 한 판 낮춘 옛 판 파일로 만든다(헤더 판·CRC만 — 리더는 판 검사 전에 assetId를 읽는다).
Array<uint8> OldVersion(Allocator& allocator, Span<const uint8> package) noexcept {
    Array<uint8> old(allocator);
    CHECK(old.TryAppend(package));
    if (old.Size() >= PackageHeaderBytes) {
        StoreLittleEndian<uint16>(old.Data() + 4, static_cast<uint16>(PackageFormatVersion - 1));
        FixHeaderCrc(old);
    }

    return old;
}

// 색인 검증에 from의 MissingDependency가 있는지다.
bool Missing(AssetEnv& env, AssetService& service, AssetId from) noexcept {
    Array<AssetIndexDiagnostic> found(env.allocator);
    CHECK(service.Index().Verify(nullptr, found));
    for (const AssetIndexDiagnostic& diagnostic : found) {
        if (diagnostic.code == AssetDiagnosticCode::MissingDependency && diagnostic.asset == from) {
            return true;
        }
    }

    return false;
}

// HeroId 별칭 둘이다: `/Game/Gem_old`(지정 출력 경로 별칭 시험)과 `/Game/OldHero`(다른 경로의
// 별칭이 지정 id를 가리킨다 — 항목은 경로 키 byte 순).
bool PutHeroAlias(AssetEnv& env, ImportScene& scene) noexcept {
    StringBuilder<512> json(env.allocator);
    const auto entry = [&](StringView path) noexcept {
        return json.TryAppend("{\"path\": \"") && json.TryAppend(path) &&
               json.TryAppend("\", \"asset\": \"") && json.TryAppendFormat("{}", FixedId(HeroId)) &&
               json.TryAppend("\", \"created\": \"2026-11-22T00:00:00Z\", \"days\": 90}");
    };
    return json.TryAppend("{\"version\": 1, \"aliases\": [") && entry("/Game/Gem_old") &&
           json.TryAppend(", ") && entry("/Game/OldHero") && json.TryAppend("]}") &&
           scene.files.AddFile("Config/AssetAliases.json", Bytes(json.View()));
}

} // namespace

// 지정 id: 주 출력·추가 출력 extra는 지정 값, base는 새 id, 파일 헤더·색인, 옛 id를 Hard로 건
// Villain의 MissingDependency가 사라지고 다른 경로 별칭이 다시 이어진다, 재임포트가 id를 지킨다.
// 거부(원본을 읽기 전 — 임포터를 부르지 않음): 색인·열린 패키지·요청 안 점유, 항목 규칙(빈 키·
// 규칙 위반·대소문자만 다른 키·0 id·상한), 자기 별칭 경로, 디스크에만 있는 주·출력 경로. 만들지
// 않은 출력 키는 임포터 뒤 거부(아무것도 쓰지 않음)이고 같은 id로 다시 하면 성공한다. 재임포트
// 구성원의 id는 InvalidImportOption이다.
TEST(AssetImport_FixedId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportScene scene(env, sources, "import-fixed-id");
    REQUIRE(scene.ready);
    REQUIRE(scene.files.AddFile("Content/Villain.rasset", sources.villain.View()));
    REQUIRE(PutHeroAlias(env, scene));
    REQUIRE(scene.PutSource(RockSource, "value=4\noutputs=extra,base:BaseGameAsset"));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    CHECK(Missing(env, service, FixedId(VillainId)));
    const String source = scene.Absolute(env.allocator, RockSource);
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, source.View()}};
    const AssetId hero = FixedId(HeroId);
    const AssetId extra = FixedId(ExtraId);
    const AssetImportOutputId outputs[] = {{"extra", extra}};
    TextDiagnostics diagnostics(env.allocator);
    AssetImportResult result(env.allocator);
    AssetDiagnostic failure;
    // 자기 id의 별칭 경로(`/Game/OldHero` → hero)에 같은 id로 다시 만들기는 DuplicatePath다(별칭을
    // 먼저 지운다).
    CHECK(!service.Import(scene.lock, "/Game/OldHero", inputs, {}, {}, diagnostics, result, nullptr,
                          &failure, AssetImportIds{hero, {}}) &&
          failure.code == AssetDiagnosticCode::DuplicatePath && failure.related == hero &&
          scene.test.calls == 0);
    REQUIRE(service.Import(scene.lock, "/Game/Hero", inputs, {}, {}, diagnostics, result, nullptr,
                           &failure, AssetImportIds{hero, outputs}));
    REQUIRE(result.outputs.Size() == 2);
    CHECK(result.id == hero && result.outputs[0].key.View() == "extra" &&
          result.outputs[0].id == extra && !result.outputs[1].id.IsNull() &&
          result.outputs[1].id != hero && result.outputs[1].id != extra);
    auto main = ReadFile(env, scene, "Content/Hero.rasset");
    auto output = ReadFile(env, scene, "Content/Hero_extra.rasset");
    REQUIRE(main && output);
    CHECK(main.Value().header.assetId == hero && output.Value().header.assetId == extra);
    CHECK(service.Index().FindById(hero) && service.Index().FindById(extra));
    CHECK(!Missing(env, service, FixedId(VillainId)) && Matches(env, scene, service.Index()));
    auto aliases = service.Aliases(AssetMount::Game);
    REQUIRE(aliases);
    auto oldPath = ParseLogicalPath(env.allocator, "/Game/OldHero");
    REQUIRE(oldPath);
    const usize alias = aliases.Value()->Find(oldPath.Value().Key());
    REQUIRE(alias != AssetAliasNone);
    CHECK(aliases.Value()->At(alias).asset == hero);

    // 재임포트는 id를 지킨다.
    {
        AssetImportResult again(env.allocator);
        REQUIRE(service.Reimport(scene.lock, "/Game/Hero", {}, {}, diagnostics, again));
        bool extraKept = false;
        for (const AssetImportOutput& one : again.outputs) {
            extraKept = extraKept || (one.key.View() == "extra" && one.id == extra);
        }

        CHECK(again.id == hero && extraKept);
    }

    // 원본을 읽기 전 거부(임포터를 부르지 않고 파일을 쓰지 않는다).
    REQUIRE(scene.files.AddFile("Content/Stray.rasset", Bytes("junk")) &&
            scene.files.AddFile("Content/Gem_extra.rasset", Bytes("junk")));
    auto pendingPath = ParseLogicalPath(env.allocator, "/Game/Pending");
    REQUIRE(pendingPath);
    const AssetId pending = FixedId(FreshId + 1);
    REQUIRE(service.Packages().Create(pendingPath.Value(), IdOf<TestAsset>(), pending));
    const uint32 calls = scene.test.calls;
    const uint32 opens = scene.files.opens;
    const usize packages = PackageFiles(scene);
    const auto rejected = [&](StringView path, const AssetImportIds& ids, AssetDiagnosticCode code,
                              AssetId related, uint64 detail) noexcept {
        AssetImportResult out(env.allocator);
        AssetDiagnostic diagnostic;
        auto imported = service.Import(scene.lock, path, inputs, {}, {}, diagnostics, out, nullptr,
                                       &diagnostic, ids);
        return !imported && diagnostic.code == code && diagnostic.related == related &&
               diagnostic.detail == detail && out.id.IsNull();
    };
    const AssetId fresh = FixedId(FreshId);
    const AssetId other = FixedId(FreshId + 2);
    const AssetImportOutputId takenOutput[] = {{"extra", extra}};
    const AssetImportOutputId sameAsMain[] = {{"extra", fresh}};
    const AssetImportOutputId twice[] = {{"a", other}, {"b", other}};
    const AssetImportOutputId emptyKey[] = {{"", other}};
    const AssetImportOutputId badKey[] = {{"bad-key", other}};
    const AssetImportOutputId caseOnly[] = {{"extra", other}, {"EXTRA", fresh}};
    const AssetImportOutputId nullId[] = {{"extra", AssetId{}}};
    const AssetImportOutputId gemOutput[] = {{"extra", other}};
    const AssetImportOutputId aliasOutput[] = {{"old", other}};
    // 추가 출력 상한은 MaxImporterOutputs - 1(주 출력 포함)이다.
    Array<AssetImportOutputId> many(env.allocator);
    REQUIRE(many.TryResize(MaxImporterOutputs));
    constexpr auto Taken = AssetDiagnosticCode::DuplicateAssetId;
    constexpr auto Option = AssetDiagnosticCode::InvalidImportOption;
    CHECK(rejected("/Game/Other", AssetImportIds{hero, {}}, Taken, hero, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{fresh, takenOutput}, Taken, extra, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{pending, {}}, Taken, pending, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{fresh, sameAsMain}, Taken, fresh, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{{}, twice}, Taken, other, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{{}, emptyKey}, Option, {}, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{{}, badKey}, Option, {}, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{{}, caseOnly}, Option, {}, 1));
    CHECK(rejected("/Game/Other", AssetImportIds{{}, nullId}, Option, {}, 0));
    CHECK(rejected("/Game/Other", AssetImportIds{{}, many.View()}, Option, {},
                   MaxImporterOutputs - 1));
    // 다른 에셋의 별칭 경로(주·지정 출력).
    CHECK(rejected("/Game/OldHero", AssetImportIds{fresh, {}}, AssetDiagnosticCode::DuplicatePath,
                   hero, 0));
    CHECK(rejected("/Game/Gem", AssetImportIds{{}, aliasOutput}, AssetDiagnosticCode::DuplicatePath,
                   hero, 0));
    CHECK(rejected("/Game/Stray", AssetImportIds{}, AssetDiagnosticCode::DuplicatePath, {}, 0));
    CHECK(rejected("/Game/Gem", AssetImportIds{{}, gemOutput}, AssetDiagnosticCode::DuplicatePath,
                   {}, 0));
    // 원본을 열지도 않았다(원본 읽기는 같은 파일 시스템을 지난다).
    CHECK(scene.test.calls == calls && scene.files.opens == opens &&
          PackageFiles(scene) == packages);
    REQUIRE(service.Packages().Close(pending));
    scene.files.Remove("Content/Stray.rasset");
    scene.files.Remove("Content/Gem_extra.rasset");

    // 만들지 않은 출력 키: 임포터 뒤 거부, 아무것도 쓰지 않는다. 같은 id로 다시 하면 성공한다.
    const AssetImportOutputId missing[] = {{"missing", other}};
    const usize open = service.Packages().Count();
    CHECK(rejected("/Game/Gem", AssetImportIds{fresh, missing}, Option, {}, 0));
    CHECK(scene.test.calls == calls + 1 && PackageFiles(scene) == packages - 2 &&
          !service.Index().FindById(fresh) && service.Packages().Count() == open);
    const AssetImportOutputId named[] = {{"extra", other}};
    AssetImportResult retried(env.allocator);
    REQUIRE(service.Import(scene.lock, "/Game/Gem", inputs, {}, {}, diagnostics, retried, nullptr,
                           nullptr, AssetImportIds{fresh, named}));
    CHECK(retried.id == fresh && retried.outputs.Size() == 2 && retried.outputs[0].id == other &&
          Matches(env, scene, service.Index()));

    // 재임포트 구성원의 id.
    AssetImportGroupMember member;
    member.path = "/Game/Hero";
    member.reimport = true;
    member.ids.main = hero;
    AssetImportResult groupResult(env.allocator);
    AssetDiagnostic groupFailure;
    CHECK(!service.ImportGroup(scene.lock, Span<const AssetImportGroupMember>(&member, 1),
                               diagnostics, Span<AssetImportResult>(&groupResult, 1), nullptr,
                               &groupFailure) &&
          groupFailure.code == Option && groupFailure.detail == 0);
}

// 옛 판 파일(헤더 판 한 단계 아래 — UnsupportedVersion): 색인 진단에 헤더 id가 있고 진단 줄이 그
// id를 적는다. 같은 경로는 디스크 점유(DuplicatePath — 임포터를 부르지 않음), 다른 경로의 같은 id는
// DuplicateAssetId다. 파일을 지우면 같은 id로 다시 만들고 참조자(Villain)가 이어진다.
TEST(AssetImport_FixedIdOldFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportScene scene(env, sources, "import-fixed-id-old");
    REQUIRE(scene.ready);
    const Array<uint8> old = OldVersion(env.allocator, sources.hero.View());
    REQUIRE(scene.files.AddFile("Content/Hero.rasset", old.View()) &&
            scene.files.AddFile("Content/Villain.rasset", sources.villain.View()));
    REQUIRE(scene.PutSource(RockSource, "value=1"));
    const String source = scene.Absolute(env.allocator, RockSource);
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, source.View()}};
    const AssetId hero = FixedId(HeroId);
    TextDiagnostics diagnostics(env.allocator);
    {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        const AssetIndexDiagnostic* unsupported = nullptr;
        for (const AssetIndexDiagnostic& diagnostic : service.Index().Diagnostics()) {
            unsupported = diagnostic.code == AssetDiagnosticCode::UnsupportedVersion ? &diagnostic
                                                                                     : unsupported;
        }

        REQUIRE(unsupported != nullptr);
        CHECK(unsupported->asset == hero);
        StringBuilder<256> line(env.allocator);
        REQUIRE(AppendAssetIndexDiagnosticLine(line, scene.layout, *unsupported));
        StringBuilder<64> idText(env.allocator);
        REQUIRE(idText.TryAppendFormat(" asset {}\n", hero));
        CHECK(line.View().StartsWith("UnsupportedVersion: Content/Hero.rasset: package check "
                                     "failed") &&
              line.View().EndsWith(idText.View()));
        const uint32 calls = scene.test.calls;
        AssetImportResult result(env.allocator);
        AssetDiagnostic failure;
        CHECK(!service.Import(scene.lock, "/Game/Hero", inputs, {}, {}, diagnostics, result,
                              nullptr, &failure, AssetImportIds{hero, {}}) &&
              failure.code == AssetDiagnosticCode::DuplicatePath);
        CHECK(!service.Import(scene.lock, "/Game/Elsewhere", inputs, {}, {}, diagnostics, result,
                              nullptr, &failure, AssetImportIds{hero, {}}) &&
              failure.code == AssetDiagnosticCode::DuplicateAssetId && failure.related == hero);
        CHECK(scene.test.calls == calls && !scene.files.Has("Content/Elsewhere.rasset"));
    }

    // 옛 파일을 지우고 같은 id로 다시 만든다.
    scene.files.Remove("Content/Hero.rasset");
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    CHECK(Missing(env, service, FixedId(VillainId)));
    AssetImportResult result(env.allocator);
    REQUIRE(service.Import(scene.lock, "/Game/Hero", inputs, {}, {}, diagnostics, result, nullptr,
                           nullptr, AssetImportIds{hero, {}}));
    CHECK(result.id == hero && !Missing(env, service, FixedId(VillainId)) &&
          service.Index().Diagnostics().IsEmpty() && Matches(env, scene, service.Index()));
}

// 묶음: 구성원 사이 주 = 주, 주 = 다른 구성원 지정 출력은 DuplicateAssetId(related = 그 id, detail
// = 뒤 구성원 번호 — 아무것도 쓰지 않음), id 준 새 구성원과 재임포트 구성원이 섞인 묶음은 성공,
// 재임포트 구성원의 id는 InvalidImportOption(detail = 구성원 번호)이다.
TEST(AssetImport_FixedIdGroup) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportScene scene(env, sources, "import-fixed-id-group");
    REQUIRE(scene.ready);
    REQUIRE(scene.PutSource("SourceArt/A.trock", "value=2") &&
            scene.PutSource("SourceArt/B.trock", "value=3\noutputs=extra") &&
            scene.PutSource("SourceArt/C.trock", "value=4"));
    const String aFile = scene.Absolute(env.allocator, "SourceArt/A.trock");
    const String bFile = scene.Absolute(env.allocator, "SourceArt/B.trock");
    const String cFile = scene.Absolute(env.allocator, "SourceArt/C.trock");
    const AssetImportSourceInput aInputs[] = {{DefaultImportSourceRole, aFile.View()}};
    const AssetImportSourceInput bInputs[] = {{DefaultImportSourceRole, bFile.View()}};
    const AssetImportSourceInput cInputs[] = {{DefaultImportSourceRole, cFile.View()}};
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId shared = FixedId(FreshId);
    const usize packages = PackageFiles(scene);
    TextDiagnostics diagnostics(env.allocator);
    const auto group = [&](Span<const AssetImportGroupMember> members,
                           AssetDiagnostic& failure) noexcept {
        AssetImportResult results[] = {AssetImportResult(env.allocator),
                                       AssetImportResult(env.allocator)};
        auto imported = service.ImportGroup(scene.lock, members, diagnostics,
                                            Span<AssetImportResult>(results, members.Size()),
                                            nullptr, &failure);
        return imported ? results[0].id : AssetId{};
    };
    AssetImportGroupMember members[2];
    members[0].path = "/Game/A";
    members[0].sources = aInputs;
    members[0].ids.main = shared;
    members[1].path = "/Game/B";
    members[1].sources = bInputs;
    members[1].ids.main = shared;
    AssetDiagnostic failure;
    CHECK(group(members, failure).IsNull() &&
          failure.code == AssetDiagnosticCode::DuplicateAssetId && failure.related == shared &&
          failure.detail == 1);
    const AssetImportOutputId extra[] = {{"extra", shared}};
    members[1].ids = AssetImportIds{{}, extra};
    CHECK(group(members, failure).IsNull() &&
          failure.code == AssetDiagnosticCode::DuplicateAssetId && failure.related == shared &&
          failure.detail == 1);
    CHECK(PackageFiles(scene) == packages && scene.test.calls == 0);

    // id 준 새 구성원 + 재임포트 구성원.
    AssetImportResult cResult(env.allocator);
    REQUIRE(service.Import(scene.lock, "/Game/C", cInputs, {}, {}, diagnostics, cResult));
    members[1] = AssetImportGroupMember{};
    members[1].path = "/Game/C";
    members[1].reimport = true;
    CHECK(group(members, failure) == shared);
    CHECK(service.Index().FindById(shared) && service.Index().FindById(cResult.id) &&
          Matches(env, scene, service.Index()));

    // 재임포트 구성원의 id.
    members[0] = AssetImportGroupMember{};
    members[0].path = "/Game/A";
    members[0].reimport = true;
    members[1].ids.main = cResult.id;
    CHECK(group(members, failure).IsNull() &&
          failure.code == AssetDiagnosticCode::InvalidImportOption && failure.detail == 1);
}

// 할당 실패: 지정 id(주·추가 출력)가 있는 임포트의 모든 할당 실패가 OutOfMemory이고 파일·색인·열린
// 패키지가 그대로다(GC 표 실패·성공 뒤 닫기는 삼킨 성공). 성공하면 지정 id다.
TEST(AssetImport_FixedIdAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportScene scene(env, sources, "import-fixed-id-oom");
    REQUIRE(scene.ready);
    REQUIRE(scene.PutSource(RockSource, "value=2\noutputs=extra,other"));
    REQUIRE(scene.files.AddFile("Content/Old.rasset",
                                OldVersion(env.allocator, sources.cycleA.View()).View()));
    const String source = scene.Absolute(env.allocator, RockSource);
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, source.View()}};
    const AssetId main = FixedId(FreshId);
    const AssetImportOutputId outputs[] = {{"extra", FixedId(ExtraId)}};
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        String out(env.allocator);
        REQUIRE(service.Info("/Game/Leaf", AssetInfoOptions{}, out));
        auto pendingPath = ParseLogicalPath(env.allocator, "/Game/Pending");
        REQUIRE(pendingPath);
        REQUIRE(
            service.Packages().Create(pendingPath.Value(), IdOf<TestAsset>(), FixedId(PendingId)));
        const usize open = service.Packages().Count();
        const usize packages = PackageFiles(scene);
        TextDiagnostics diagnostics(env.allocator);
        AssetImportResult result(failing);
        failing.FailOnAttempt(attempt);
        auto imported = service.Import(scene.lock, "/Game/Rock", inputs, {}, {}, diagnostics,
                                       result, nullptr, nullptr, AssetImportIds{main, outputs});
        const bool failed = failing.Failed();
        const uint32 tag = failing.FailedTag();
        failing.DisableFailure();
        if (!failed || imported) {
            REQUIRE(imported);
            CHECK(result.id == main && result.outputs.Size() == 2 &&
                  result.outputs[0].id == FixedId(ExtraId) && Matches(env, scene, service.Index()));
            if (!failed) {
                CHECK(service.Packages().Count() == open);
                break;
            }

            CHECK(tag == GcReferenceTableTag || service.Packages().Count() > open);
            scene.files.Remove("Content/Rock.rasset");
            scene.files.Remove("Content/Rock_extra.rasset");
            scene.files.Remove("Content/Rock_other.rasset");
            continue;
        }

        CHECK(!imported && imported.Error() == ErrorCode::OutOfMemory);
        CHECK(PackageFiles(scene) == packages && service.Packages().Count() == open &&
              Matches(env, scene, service.Index()));
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_import_fixed_id_tests_file
