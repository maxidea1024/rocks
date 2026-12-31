#include "AssetImportInspectTestSupport.h"
#include "AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetImportFile.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/FileError.h>

// 원본 미리 보기 시험이다(Docs/Design/MeshEditor 10.12절 3·5·9): 내용으로 임포터 고르기, 문서가
// 가리키는 외부 원본의 순서(준 것 → 문서 옆 → 기록 → 없음), 재임포트에서 늘고 준 참조, 새 파일로
// 바꾸기, 미리 보기 실패, 등록 규칙, 할당 실패.
using namespace rocks;
namespace asset_import_inspect_tests_file {

using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

namespace {

constexpr StringView SceneFile = "SourceArt/House.tscene";

// 문서 임포터 둘을 등록한 장면이다. 원본의 value 합이 어느 파일을 읽었는지 알린다.
struct InspectScene {
    InspectScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : env(env), base(env, sources, tag), diagnostics(env.allocator), result(env.allocator),
          warnings(env.allocator) {
        auto first = base.importers.Register(scene);
        auto second = base.importers.Register(rig);
        ready = base.ready && first && second && base.files.AddDirectory("SourceArt/Parts") &&
                base.files.AddDirectory("SourceArt/Other") &&
                base.PutSource("SourceArt/Parts/A.tpart", "value=10") &&
                base.PutSource("SourceArt/Parts/B.tpart", "value=200") &&
                base.PutSource("SourceArt/Other/A.tpart", "value=3000");
        if (first && second) {
            sceneToken = rocks::Move(first.Value());
            rigToken = rocks::Move(second.Value());
        }
    }

    Result<void> Import(AssetService& service, StringView target, StringView importer = {},
                        Span<const AssetImportSourceInput> extra = {}) noexcept {
        const String file = base.Absolute(env.allocator, SceneFile);
        Array<AssetImportSourceInput> inputs(env.allocator);
        CHECK(inputs.TryPushBack({DefaultImportSourceRole, file.View()}) &&
              inputs.TryAppend(extra));
        warnings.Clear();
        failure = {};
        return service.Import(base.lock, target, inputs.View(), importer, {}, diagnostics, result,
                              &warnings, &failure);
    }

    Result<void> Reimport(AssetService& service, StringView target,
                          Span<const AssetImportSourceInput> overrides = {},
                          bool replace = false) noexcept {
        warnings.Clear();
        failure = {};
        return service.Reimport(base.lock, target, overrides, {}, diagnostics, result, &warnings,
                                &failure, replace);
    }

    // 저장된 주 출력의 value다(다시 연 패키지는 닫는다).
    int32 Value(AssetService& service) noexcept {
        if (!service.Packages().Open(result.id)) {
            return -1;
        }

        const TestAsset* asset = Representative(service.Packages(), result.id);
        const int32 value = asset != nullptr ? asset->value : -1;
        CHECK(service.Packages().Close(result.id));
        return value;
    }

    usize Missing() const noexcept {
        usize count = 0;
        for (const EditorWarning& warning : warnings) {
            count += warning.diagnostic.code == AssetDiagnosticCode::MissingSourceIgnored ? 1 : 0;
        }

        return count;
    }

    AssetEnv& env;
    ImportScene base;
    SceneImporter scene{false};
    SceneImporter rig{true};
    AssetImporterRegistration sceneToken;
    AssetImporterRegistration rigToken;
    TextDiagnostics diagnostics;
    AssetImportResult result;
    Array<EditorWarning> warnings;
    AssetDiagnostic failure;
    bool ready = false;
};

} // namespace

// 이름 없이 고르면 내용이 임포터를 정하고 기록도 그 임포터다. 이름으로 고르면 그대로다. 표에 없는
// 이름은 Unsupported이고 아무것도 만들지 않는다. FindImporter는 같은 답이다.
TEST(AssetImportInspect_ChoosesImporter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-choose");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const String file = scene.base.Absolute(env.allocator, SceneFile);

    REQUIRE(scene.base.PutSource(SceneFile, "value=1"));
    CHECK(service.FindImporter(file.View()) == &scene.scene);
    REQUIRE(scene.Import(service, "/Game/Plain"));
    CHECK(scene.scene.inner.calls == 1 && scene.rig.inner.calls == 0);

    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nrig=1"));
    CHECK(service.FindImporter(file.View()) == &scene.rig);
    REQUIRE(scene.Import(service, "/Game/Rig"));
    CHECK(scene.scene.inner.calls == 1 && scene.rig.inner.calls == 1);
    auto package = ReadFile(env, scene.base, "Content/Rig.rasset");
    REQUIRE(package);
    auto record = ReadImportRecord(env.allocator, scene.result.id, package.Value().importRecord);
    REQUIRE(record);
    CHECK(record.Value().importerId == scene.rig.Info().id);

    // 재임포트는 기록의 임포터다. 문서에서 스킨이 없어져도 형식을 바꾸지 않는다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=2"));
    REQUIRE(scene.Reimport(service, "/Game/Rig"));
    CHECK(scene.rig.inner.calls == 2 && scene.scene.inner.calls == 1);

    // 이름으로 고른 임포터는 바꾸지 않는다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nrig=1"));
    REQUIRE(scene.Import(service, "/Game/Forced", "SceneImporter"));
    CHECK(scene.scene.inner.calls == 2 && scene.rig.inner.calls == 2);

    // 표에 없는 임포터다. FindImporter는 확장자 기본으로 답하고 원인은 임포트가 알린다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nimporter=Nowhere"));
    CHECK(service.FindImporter(file.View()) == &scene.scene);
    auto refused = scene.Import(service, "/Game/Nowhere");
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported &&
          scene.failure.code == AssetDiagnosticCode::UnsupportedSourceFormat);
    CHECK(!scene.base.files.Has("Content/Nowhere.rasset") &&
          Matches(env, scene.base, service.Index()));

    // 확장자가 없거나 모르는 파일, 없는 파일이다.
    CHECK(service.FindImporter("C:/Nowhere/Bare") == nullptr &&
          service.FindImporter("C:/Nowhere/Bare.unknown") == nullptr &&
          service.FindImporter("C:/Nowhere/Gone.tscene") == &scene.scene);
}

// 외부 원본의 순서다: 준 것 → 문서 옆 파일 → (재임포트) 기록 → 없음.
TEST(AssetImportInspect_ExternalSources) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-sources");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const String other = scene.base.Absolute(env.allocator, "SourceArt/Other/A.tpart");

    // 문서 옆 파일이다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,./Parts/B.tpart"));
    REQUIRE(scene.Import(service, "/Game/Beside"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0,part:1," && scene.Value(service) == 211 &&
          scene.warnings.IsEmpty());

    // 준 원본이 문서 옆 파일보다 앞선다.
    const AssetImportSourceInput given[] = {{"part:0", other.View()}};
    REQUIRE(scene.Import(service, "/Game/Given", {}, given));
    CHECK(scene.Value(service) == 3201);

    // 없어도 되는 원본이 없으면 그 역할 없이 진행하고 경고한다.
    REQUIRE(scene.base.PutSource(
        SceneFile, "value=1\nparts=?Parts/Gone.tpart,?http://site/x.tpart,?Parts/B.tpart"));
    REQUIRE(scene.Import(service, "/Game/Optional"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:2," && scene.Value(service) == 201);
    REQUIRE(scene.Missing() == 2);
    CHECK(scene.warnings[0].kind == EditorWarningKind::ImportWarning &&
          scene.warnings[0].diagnostic.asset == scene.result.id &&
          scene.warnings[0].diagnostic.detail == 0 && scene.warnings[1].diagnostic.detail == 1);

    // 꼭 있어야 하는 원본이 없으면 실패다. 임포터를 부르지 않는다.
    const uint32 calls = scene.scene.inner.calls;
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,Parts/Gone.tpart"));
    auto missing = scene.Import(service, "/Game/Required");
    CHECK(!missing && missing.Error() == ErrorCode::NotFound &&
          scene.failure.code == AssetDiagnosticCode::MissingSource && scene.failure.detail == 1);
    CHECK(scene.scene.inner.calls == calls && !scene.base.files.Has("Content/Required.rasset"));

    // 있는지 확인할 수 없는 파일(꺼진 서버 등)은 없는 파일과 같다. 꼭 있어야 하면 원인을 알린다.
    scene.base.files.faults.exists = MemoryError;
    scene.base.files.faults.existsSuffix = "Parts/B.tpart";
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,?Parts/B.tpart"));
    REQUIRE(scene.Import(service, "/Game/Offline"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0," && scene.Missing() == 1);
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,Parts/B.tpart"));
    auto offline = scene.Import(service, "/Game/OfflineRequired");
    CHECK(!offline && offline.Error() == FileErrorCode(MemoryError) &&
          scene.failure.code == AssetDiagnosticCode::InvalidSource && scene.failure.detail == 1);
    scene.base.files.faults.exists = {};

    // 문서가 가리키지 않는 역할을 주면 거부한다. 읽지 않을 파일을 조용히 받지 않는다.
    const uint32 before = scene.scene.inner.calls;
    REQUIRE(scene.base.PutSource(SceneFile, "value=1"));
    const AssetImportSourceInput stray[] = {{"part:7", other.View()}};
    auto refused = scene.Import(service, "/Game/Stray", {}, stray);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument &&
          scene.failure.code == AssetDiagnosticCode::InvalidImportOption &&
          scene.failure.detail == 1 && scene.scene.inner.calls == before);
    CHECK(Matches(env, scene.base, service.Index()));
}

// 재임포트는 바뀐 문서의 참조를 따른다.
TEST(AssetImportInspect_Reimport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-reimport");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const String other = scene.base.Absolute(env.allocator, "SourceArt/Other/A.tpart");

    // 문서 옆에 없는 파일을 다른 자리에서 준 임포트는 기록의 파일을 다시 쓴다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Elsewhere.tpart"));
    const AssetImportSourceInput given[] = {{"part:0", other.View()}};
    REQUIRE(scene.Import(service, "/Game/House", {}, given));
    // 이름이 다른 파일을 대신 쓴 것은 알린다.
    REQUIRE(scene.Reimport(service, "/Game/House"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0," && scene.Value(service) == 3001);
    REQUIRE(scene.warnings.Size() == 1);
    CHECK(scene.warnings[0].diagnostic.code == AssetDiagnosticCode::RecordedSourceUsed &&
          scene.warnings[0].diagnostic.detail == 0);

    // 문서가 옆 파일을 가리키게 바뀌면 기록보다 앞선다. 새 참조도 읽는다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,Parts/B.tpart"));
    REQUIRE(scene.Reimport(service, "/Game/House"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0,part:1," && scene.Value(service) == 211);

    // 없어진 참조의 기록 역할은 버린다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/B.tpart"));
    REQUIRE(scene.Reimport(service, "/Game/House"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0," && scene.Value(service) == 201);

    // 역할을 주면 그것이 앞선다.
    REQUIRE(scene.Reimport(service, "/Game/House", given));
    CHECK(scene.Value(service) == 3001 && scene.warnings.IsEmpty());

    // 기록에 없는 역할도 문서가 가리키면 받는다. 문서가 가리키지 않으면 거부한다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/B.tpart,?Gone.tpart"));
    const AssetImportSourceInput fresher[] = {{"part:1", other.View()}};
    REQUIRE(scene.Reimport(service, "/Game/House", fresher));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0,part:1," && scene.Value(service) == 3201);
    const AssetImportSourceInput stray[] = {{"part:7", other.View()}};
    auto refused = scene.Reimport(service, "/Game/House", stray);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument &&
          scene.failure.code == AssetDiagnosticCode::InvalidImportOption &&
          scene.failure.detail == 0);

    // 역할 없는 원본 하나는 주 원본만 바꾼다. 외부 파일은 새 문서 옆 → 기록 순서다.
    REQUIRE(
        scene.base.PutSource("SourceArt/Other/Moved.tscene", "value=7\nparts=B.tpart,./A.tpart"));
    const String moved = scene.base.Absolute(env.allocator, "SourceArt/Other/Moved.tscene");
    const AssetImportSourceInput mainOnly[] = {{{}, moved.View()}};
    REQUIRE(scene.Reimport(service, "/Game/House", mainOnly));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0,part:1," &&
          scene.Value(service) == 3207 && scene.warnings.IsEmpty());

    // 새 파일로 바꾸면 새 파일 옆에서 찾고 옛 기록은 쓰지 않는다.
    REQUIRE(scene.base.PutSource("SourceArt/Other/New.tscene", "value=5\nparts=A.tpart,?B.tpart"));
    const String fresh = scene.base.Absolute(env.allocator, "SourceArt/Other/New.tscene");
    const AssetImportSourceInput replacement[] = {{{}, fresh.View()}};
    REQUIRE(scene.Reimport(service, "/Game/House", replacement, true));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0," && scene.Value(service) == 3005 &&
          scene.Missing() == 1);

    // 미리 보기가 실패하면 에셋은 그대로다.
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(scene.base.files.Bytes("Content/House.rasset")));
    REQUIRE(scene.base.PutSource("SourceArt/Other/New.tscene", "value=9\nbroken=1"));
    auto corrupt = scene.Reimport(service, "/Game/House");
    CHECK(!corrupt && corrupt.Error() == ErrorCode::CorruptData &&
          scene.failure.code == AssetDiagnosticCode::InvalidSource);
    REQUIRE(scene.base.PutSource("SourceArt/Other/New.tscene", "value=9\nbroken=2"));
    auto unsupported = scene.Reimport(service, "/Game/House");
    CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported &&
          scene.failure.code == AssetDiagnosticCode::UnsupportedSourceFormat);
    CHECK(SameBytes(scene.base.files.Bytes("Content/House.rasset"), before.View()) &&
          Matches(env, scene.base, service.Index()));
}

// 없어도 되는 원본이 잠시 없는 재임포트는 그 원본과, 그래서 만들지 못한 출력을 기록에 남긴다.
// 파일이 돌아오면 다시 쓴다. 문서가 더는 가리키지 않으면 그때 정리한다.
TEST(AssetImportInspect_KeepsMissingRecords) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-keep");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const String other = scene.base.Absolute(env.allocator, "SourceArt/Other/A.tpart");
    // 저장된 소유 기록의 원본·출력 수를 본다. 읽은 기록은 kept에 둔다.
    ImportRecord kept(env.allocator);
    auto expectRecord = [&](usize sourceCount, usize outputCount) noexcept {
        auto package = ReadFile(env, scene.base, "Content/House.rasset");
        REQUIRE(package);
        auto read = ReadImportRecord(env.allocator, scene.result.id, package.Value().importRecord);
        REQUIRE(read);
        CHECK(read.Value().sources.Size() == sourceCount &&
              read.Value().outputs.Size() == outputCount);
        kept = rocks::Move(read.Value());
    };
    auto orphans = [&]() noexcept {
        usize count = 0;
        for (const EditorWarning& warning : scene.warnings) {
            count += warning.kind == EditorWarningKind::OrphanedOutput ? 1 : 0;
        }

        return count;
    };

    // 다른 자리의 파일을 준 임포트다. outputs 줄은 그 원본에서 나온 출력의 대역이다.
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=?Elsewhere.tpart\noutputs=skin"));
    const AssetImportSourceInput given[] = {{"part:0", other.View()}};
    REQUIRE(scene.Import(service, "/Game/House", {}, given));
    expectRecord(2, 2);

    scene.base.files.Remove("SourceArt/Other/A.tpart");
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=?Elsewhere.tpart"));
    REQUIRE(scene.Reimport(service, "/Game/House"));
    CHECK(scene.scene.inner.LastRoles() == "source," && scene.Missing() == 1 && orphans() == 0);
    expectRecord(2, 2);
    REQUIRE(kept.sources.Size() == 2);
    CHECK(kept.sources[1].role.View() == "part:0" &&
          kept.sources[1].relativePath.View() == "SourceArt/Other/A.tpart" &&
          kept.sources[1].bytes == 10);

    REQUIRE(scene.base.PutSource("SourceArt/Other/A.tpart", "value=4000"));
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=?Elsewhere.tpart\noutputs=skin"));
    REQUIRE(scene.Reimport(service, "/Game/House"));
    CHECK(scene.scene.inner.LastRoles() == "source,part:0," && scene.Value(service) == 4001 &&
          scene.Missing() == 0 && scene.result.outputs.Size() == 1);

    REQUIRE(scene.base.PutSource(SceneFile, "value=1"));
    REQUIRE(scene.Reimport(service, "/Game/House"));
    CHECK(orphans() == 1);
    expectRecord(1, 1);
    CHECK(Matches(env, scene.base, service.Index()));
}

// 고정 역할이 하나가 아니면 등록하지 않는다(같은 역할 두 번은 AssetImportNumbered_Refusals).
TEST(AssetImportInspect_Rules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterTable table(env.allocator, env.types);
    static constexpr StringView TwoRoles[] = {"a", "b"};
    AssetImporterInfo info = SceneInfo(false);
    info.roles = TwoRoles;
    TestImporter two(info);
    CHECK(table.Register(two).Error() == ErrorCode::InvalidArgument);

    info = SceneInfo(false);
    info.variableSourcesOnly = true;
    TestImporter variable(info);
    CHECK(table.Register(variable).Error() == ErrorCode::InvalidArgument);

    AssetImportInspection inspection(env.allocator);
    REQUIRE(inspection.AddSource("part:0", "A.tpart", true));
    CHECK(inspection.sources.Size() == 1 && inspection.sources[0].path.View() == "A.tpart" &&
          inspection.sources[0].number == NoImportSourceNumber);
}

// 에셋을 만들지 않는 읽기다(10.14절 1): 주 파일과 꼭 필요한 옆 파일만 순서대로 읽는다. 실패하면
// out은 그대로고 만든 파일이 없다.
TEST(AssetImportInspect_ReadFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-read");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const String path = scene.base.Absolute(env.allocator, SceneFile);
    const auto textOf = [](const AssetImportSource& source) noexcept {
        return StringView(reinterpret_cast<const char*>(source.bytes.Data()), source.bytes.Size());
    };

    REQUIRE(scene.base.PutSource(
        SceneFile, "value=1\nparts=?Parts/A.tpart,./Parts/B.tpart,?Parts/Gone.tpart"));
    AssetImportFile file(env.allocator);
    AssetDiagnostic failure;
    REQUIRE(service.ReadImportFile(path.View(), file, &failure));
    REQUIRE(file.sources.Size() == 2 && file.storage.Size() == 2);
    CHECK(file.sources[0].role == DefaultImportSourceRole && file.sources[0].path == path.View());
    CHECK(file.sources[1].role == "part:1" && textOf(file.sources[1]) == "value=200" &&
          file.sources[1].path.EndsWith("SourceArt/Parts/B.tpart"));
    CHECK(!file.location.absolute && file.location.relative.View().EndsWith("House.tscene"));
    CHECK(scene.scene.inner.calls == 0 && Matches(env, scene.base, service.Index()));

    // 이동해도 view가 유효하다.
    AssetImportFile moved = rocks::Move(file);
    REQUIRE(moved.sources.Size() == 2);
    CHECK(moved.sources[1].role == "part:1" && textOf(moved.sources[1]) == "value=200");

    // 실패는 앞서 읽은 결과를 바꾸지 않는다.
    const auto refuses = [&](StringView from, AssetDiagnosticCode code, ErrorCode error,
                             uint64 detail) noexcept {
        failure = {};
        auto read = service.ReadImportFile(from, moved, &failure);
        return !read && read.Error() == error && failure.code == code && failure.error == error &&
               failure.detail == detail && moved.sources.Size() == 2 &&
               textOf(moved.sources[1]) == "value=200";
    };
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,Parts/Gone.tpart"));
    CHECK(refuses(path.View(), AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, 2));
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=http://site/x.tpart"));
    CHECK(refuses(path.View(), AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, 1));
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nbroken=1"));
    CHECK(refuses(path.View(), AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 0));
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nbroken=2"));
    CHECK(refuses(path.View(), AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported,
                  0));
    const String gone = scene.base.Absolute(env.allocator, "SourceArt/Gone.tscene");
    CHECK(refuses(gone.View(), AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, 0));
    const String unknown = scene.base.Absolute(env.allocator, "SourceArt/House.unknown");
    CHECK(refuses(unknown.View(), AssetDiagnosticCode::UnsupportedSourceFormat,
                  ErrorCode::Unsupported, 0));
    CHECK(
        refuses("House.tscene", AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0));
    CHECK(Matches(env, scene.base, service.Index()));
}

// 기록 위치는 오가도 같고(10.14절 5), 있는 파일인지를 함께 알린다. 실패하면 빈 글이다.
TEST(AssetImportInspect_LocatesAndResolves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-locate");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    const String path = scene.base.Absolute(env.allocator, SceneFile);
    AssetSourceLocation location(env.allocator);
    String found(env.allocator);
    bool exists = true;
    const auto errorOf = [](const Result<void>& result) noexcept {
        return result ? ErrorCode::None : result.Error();
    };
    CHECK(errorOf(service.LocateImportFile(path.View(), location)) == ErrorCode::NotReady);
    CHECK(errorOf(service.ResolveImportFile("Project", SceneFile, found, &exists)) ==
              ErrorCode::NotReady &&
          found.IsEmpty() && !exists);
    REQUIRE(service.Initialize());

    // 파일이 없어도 위치는 있다.
    REQUIRE(service.LocateImportFile(path.View(), location));
    CHECK(!location.absolute && !location.root.IsEmpty() &&
          location.relative.View().EndsWith("House.tscene"));
    exists = true;
    REQUIRE(
        service.ResolveImportFile(location.root.View(), location.relative.View(), found, &exists));
    CHECK(found.View() == path.View() && !exists);
    REQUIRE(scene.base.PutSource(SceneFile, "value=1"));
    REQUIRE(
        service.ResolveImportFile(location.root.View(), location.relative.View(), found, &exists));
    CHECK(found.View() == path.View() && exists);
    REQUIRE(service.ResolveImportFile(location.root.View(), location.relative.View(), found));
    CHECK(found.View() == path.View());

    CHECK(errorOf(service.ResolveImportFile("NoSuchRoot", location.relative.View(), found,
                                            &exists)) == ErrorCode::NotFound &&
          found.IsEmpty() && !exists);
    CHECK(errorOf(service.LocateImportFile("House.tscene", location)) ==
          ErrorCode::InvalidArgument);
}

// 읽기의 할당 실패마다 OutOfMemory이고 out은 그대로다.
TEST(AssetImportInspect_ReadFileAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-read-oom");
    REQUIRE(scene.ready);
    REQUIRE(scene.base.PutSource(SceneFile, "value=1\nparts=Parts/A.tpart,Parts/B.tpart"));
    const String path = scene.base.Absolute(env.allocator, SceneFile);
    TaggedFailAllocator failing(env.allocator);
    AssetService service(failing, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetImportFile file(failing);
        AssetDiagnostic failure;
        failing.FailOnAttempt(attempt);
        auto read = service.ReadImportFile(path.View(), file, &failure);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        if (read) {
            CHECK(file.sources.Size() == 3);
            if (!failed) {
                break;
            }

            continue;
        }

        CHECK(read.Error() == ErrorCode::OutOfMemory && failure.code == AssetDiagnosticCode::None &&
              file.sources.IsEmpty() && file.storage.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0);
}

// 할당 실패마다 OutOfMemory이고 아무것도 남지 않는다.
TEST(AssetImportInspect_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    InspectScene scene(env, sources, "inspect-oom");
    REQUIRE(scene.ready);
    REQUIRE(scene.base.PutSource(SceneFile,
                                 "value=1\nrig=1\nparts=Parts/A.tpart,?Gone.tpart,Parts/B.tpart"));
    const String file = scene.base.Absolute(env.allocator, SceneFile);
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, scene.base.layout, scene.base.Config(env));
        REQUIRE(service.Initialize());
        AssetImportResult result(failing);
        Array<EditorWarning> warnings(failing);
        AssetDiagnostic failure;
        failing.FailOnAttempt(attempt);
        auto imported = service.Import(scene.base.lock, "/Game/House", inputs, {}, {},
                                       scene.diagnostics, result, &warnings, &failure);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        if (imported) {
            CHECK(scene.base.files.Has("Content/House.rasset") &&
                  Matches(env, scene.base, service.Index()));
            if (!failed) {
                CHECK(warnings.Size() == 1);
                break;
            }

            scene.base.files.Remove("Content/House.rasset");
            continue;
        }

        CHECK(imported.Error() == ErrorCode::OutOfMemory &&
              failure.code == AssetDiagnosticCode::None);
        CHECK(!scene.base.files.Has("Content/House.rasset") &&
              Matches(env, scene.base, service.Index()));
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_import_inspect_tests_file
