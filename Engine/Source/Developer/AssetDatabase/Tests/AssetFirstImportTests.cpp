#include "AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

// 임포트 기록 없는 에셋의 첫 임포트 시험이다(Docs/Design/AssetSystem 7.1절 32 A2q): id와 설정이
// 남고 기록이 생김, 다음 재임포트, 거부, 열린 패키지의 되돌리기, 할당 실패.
using namespace rocks;
namespace asset_first_import_tests_file {

using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

namespace {

constexpr StringView EmptyFile = "Content/Empty.rasset";

AssetImporterInfo FillerInfo() noexcept {
    AssetImporterInfo info = TestImporterInfo();
    info.id = PlainImporterId;
    info.name = "Filler";
    info.extensions = {};
    info.fillsExistingAsset = true;
    return info;
}

// 쓰기 알림을 세기만 하는 대상이다.
class CountingObserver final : public AssetReimportObserver {
public:
    Result<void> OnBeforeWrite(AssetId, ObjectHandle) noexcept override {
        ++calls;
        return Result<void>::Success();
    }

    usize calls = 0;
};

// 채우는 임포터가 있는 장면에 빈 `/Game/Empty`(note="Kept")를 만들어 둔 것이다.
struct FirstImportScene {
    FirstImportScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : env(env), scene(env, sources, tag), filler(FillerInfo()), source(env.allocator),
          diagnostics(env.allocator) {
        auto registered = scene.importers.Register(filler);
        ready = scene.ready && registered && scene.PutSource(RockSource, "value=3\nlabel=Rock");
        if (!ready) {
            return;
        }

        token = rocks::Move(registered.Value());
        source = scene.Absolute(env.allocator, RockSource);
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        Assignments note(env.allocator);
        note.Add("note=Kept");
        ready = static_cast<bool>(service.Initialize());
        auto made = ready ? service.New(scene.lock, "TestAsset", "/Game/Empty", note.list.View(),
                                        diagnostics)
                          : Result<AssetId>::Failure(ErrorCode::NotReady);
        ready = made && service.FlushCache(scene.lock);
        empty = made ? made.Value() : AssetId{};
    }

    AssetEnv& env;
    ImportScene scene;
    TestImporter filler;
    AssetImporterRegistration token;
    String source;
    TextDiagnostics diagnostics;
    AssetId empty{};
    bool ready = false;
};

} // namespace

// 새 원본을 주면 id와 사용자가 고친 값이 남고 소유 기록이 생긴다. 다음부터는 원본 없이 한다.
TEST(AssetFirstImport_FillsEmptyAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import");
    REQUIRE(at.ready);
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    const AssetImportSourceInput named[] = {{DefaultImportSourceRole, at.source.View()}};
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    AssetImportResult result(env.allocator);
    AssetDiagnostic failure;
    REQUIRE(service.Reimport(at.scene.lock, "/Game/Empty", single, {}, at.diagnostics, result,
                             nullptr, &failure));
    CHECK(result.id == at.empty && result.outputs.IsEmpty() && at.filler.calls == 1 &&
          at.filler.lastReimport && at.filler.lastExistingOutputs == 1 &&
          at.filler.lastNewOutputs == 0 && at.scene.test.calls == 0);
    CHECK(Matches(env, at.scene, service.Index()));
    const auto readBack = [&](int32 value) noexcept {
        EditorPackageSet& set = service.Packages();
        CHECK(set.Open(at.empty));
        const TestAsset* asset = Representative(set, at.empty);
        const bool same = asset != nullptr && asset->value == value &&
                          asset->label.View() == "Rock" && asset->note.View() == "Kept";
        CHECK(set.Close(at.empty));
        return same;
    };
    CHECK(readBack(3));

    auto path = ParseLogicalPath(env.allocator, "/Game/Empty");
    REQUIRE(path);
    auto entry = service.Index().FindByPath(path.Value());
    REQUIRE(entry);
    CHECK(entry.Value()->importRecord.CanReimport(at.empty) &&
          entry.Value()->importRecord.importerId == PlainImporterId &&
          entry.Value()->importRecord.outputs.Size() == 1);

    // 기록 원본으로 다시 한다.
    REQUIRE(at.scene.PutSource(RockSource, "value=8\nlabel=Rock"));
    REQUIRE(service.Reimport(at.scene.lock, "/Game/Empty", {}, {}, at.diagnostics, result));
    CHECK(at.filler.calls == 2 && readBack(8));

    // 역할 이름을 준 원본도 같다(다른 빈 에셋).
    auto other = service.New(at.scene.lock, "TestAsset", "/Game/Other", {}, at.diagnostics);
    REQUIRE(other);
    REQUIRE(service.Packages().Close(other.Value()));
    REQUIRE(service.Reimport(at.scene.lock, "/Game/Other", named, {}, at.diagnostics, result));
    CHECK(at.filler.calls == 3);
}

// 거부: 원본 없음, 모르는 역할, 채우는 임포터가 없는 타입, 다른 에셋이 소유한 출력, 열려 있음,
// 임포터 실패, 채우는 임포터 해제. 파일은 그대로다.
TEST(AssetFirstImport_Rejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import-reject");
    REQUIRE(at.ready);
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(at.scene.PutSource("SourceArt/Owner.trock", "value=1\noutputs=part"));
    const String owner = at.scene.Absolute(env.allocator, "SourceArt/Owner.trock");
    const AssetImportSourceInput ownerInput[] = {{DefaultImportSourceRole, owner.View()}};
    AssetImportResult result(env.allocator);
    REQUIRE(service.Import(at.scene.lock, "/Game/Owner", ownerInput, "TestImporter", {},
                           at.diagnostics, result));
    REQUIRE(service.New(at.scene.lock, "BaseGameAsset", "/Game/Base", {}, at.diagnostics));
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(at.scene.files.Bytes(EmptyFile)));
    const auto rejects = [&](StringView path, Span<const AssetImportSourceInput> inputs,
                             ErrorCode error, AssetDiagnosticCode code) noexcept {
        AssetDiagnostic failure;
        auto done = service.Reimport(at.scene.lock, path, inputs, {}, at.diagnostics, result,
                                     nullptr, &failure);
        return !done && done.Error() == error && failure.code == code &&
               SameBytes(at.scene.files.Bytes(EmptyFile), before.View());
    };
    CHECK(rejects("/Game/Empty", {}, ErrorCode::InvalidArgument, AssetDiagnosticCode::None));
    const AssetImportSourceInput unknownRole[] = {{"mask", at.source.View()}};
    CHECK(rejects("/Game/Empty", unknownRole, ErrorCode::InvalidArgument,
                  AssetDiagnosticCode::InvalidImportOption));
    CHECK(rejects("/Game/Base", single, ErrorCode::InvalidArgument, AssetDiagnosticCode::None));
    CHECK(
        rejects("/Game/Owner_part", single, ErrorCode::InvalidArgument, AssetDiagnosticCode::None));
    CHECK(at.filler.calls == 0);

    REQUIRE(service.Packages().Open(at.empty));
    CHECK(rejects("/Game/Empty", single, ErrorCode::Busy, AssetDiagnosticCode::None));
    REQUIRE(service.Packages().Close(at.empty));

    Assignments option(env.allocator);
    option.Add("failAt=2");
    AssetDiagnostic failure;
    CHECK(service
              .Reimport(at.scene.lock, "/Game/Empty", single, option.list.View(), at.diagnostics,
                        result, nullptr, &failure)
              .Error() == ErrorCode::Busy);
    CHECK(at.filler.calls == 1 && service.Packages().Find(at.empty) == nullptr &&
          SameBytes(at.scene.files.Bytes(EmptyFile), before.View()));

    at.token.Release();
    CHECK(rejects("/Game/Empty", single, ErrorCode::InvalidArgument, AssetDiagnosticCode::None));
}

// 읽지 못하는 기록(더 새 버전, 다른 스키마, 형식 위반)은 기록 없음으로 보지 않는다. 다른 에셋의
// 출력일 수 있다.
TEST(AssetFirstImport_RefusesUnreadableRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    const Array<uint8> records[] = {
        OneFieldRecord(env.allocator, ImportRecordSchema, ImportRecordVersion + 1),
        OneFieldRecord(env.allocator, Guid{0x7A, 0x6C}),
        OneFieldRecord(env.allocator, ImportRecordSchema, ImportRecordVersion),
    };
    for (const Array<uint8>& record : records) {
        REQUIRE(!record.IsEmpty());
        FirstImportScene at(env, sources, "first-import-unreadable");
        REQUIRE(at.ready);
        PackageWriteOptions options = EditorOptions();
        options.importRecord = record.View();
        const Array<uint8> leaf =
            Write(env.allocator, *env.source, sources.packages[4].Handle(), options);
        REQUIRE(!leaf.IsEmpty());
        // 장면이 기록 없는 Leaf를 이미 두었다.
        at.scene.files.Remove("Content/Leaf.rasset");
        REQUIRE(at.scene.files.AddFile("Content/Leaf.rasset", leaf.View()));
        const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
        AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
        REQUIRE(service.Initialize());
        AssetImportResult result(env.allocator);
        AssetDiagnostic failure;
        auto done = service.Reimport(at.scene.lock, "/Game/Leaf", single, {}, at.diagnostics,
                                     result, nullptr, &failure);
        CHECK(!done && done.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::None && at.filler.calls == 0 &&
              SameBytes(at.scene.files.Bytes("Content/Leaf.rasset"), leaf.View()));
    }
}

// 색인한 뒤 밖에서 기록이 생긴 파일은 덮지 않는다(다른 에셋의 출력일 수 있다).
TEST(AssetFirstImport_RefusesRecordAddedOutside) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import-outside");
    REQUIRE(at.ready);
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    Array<uint8> plain(env.allocator);
    REQUIRE(plain.TryAppend(at.scene.files.Bytes(EmptyFile)));
    AssetImportResult result(env.allocator);
    Array<uint8> recorded(env.allocator);
    {
        AssetService other(env.allocator, at.scene.layout, at.scene.Config(env));
        REQUIRE(other.Initialize());
        REQUIRE(other.Reimport(at.scene.lock, "/Game/Empty", single, {}, at.diagnostics, result));
        REQUIRE(recorded.TryAppend(at.scene.files.Bytes(EmptyFile)));
    }

    at.scene.files.Remove(EmptyFile);
    REQUIRE(at.scene.files.AddFile(EmptyFile, plain.View()));
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    at.scene.files.Remove(EmptyFile);
    REQUIRE(at.scene.files.AddFile(EmptyFile, recorded.View()));
    const uint32 calls = at.filler.calls;
    AssetDiagnostic failure;
    auto done = service.Reimport(at.scene.lock, "/Game/Empty", single, {}, at.diagnostics, result,
                                 nullptr, &failure);
    CHECK(!done && done.Error() == ErrorCode::StaleHandle &&
          failure.code == AssetDiagnosticCode::ExternalModification && at.filler.calls == calls &&
          SameBytes(at.scene.files.Bytes(EmptyFile), recorded.View()));
}

// 열린 빈 에셋에 넣는다: 저장하지 않고, 되돌리면 기록 없는 상태, 다시 하면 기록이 돌아온다.
// 저장하지 않은 첫 임포트 뒤에는 기록 원본으로 재임포트한다.
TEST(AssetFirstImport_OpenPackage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import-open");
    REQUIRE(at.ready);
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(at.scene.files.Bytes(EmptyFile)));
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    EditorPackageSet& set = service.Packages();
    REQUIRE(set.Open(at.empty));
    CountingObserver observer;
    AssetReimportOpenResult result(env.allocator);
    AssetDiagnostic failure;
    CHECK(service
              .ReimportOpen(at.scene.lock, "/Game/Empty", {}, {}, observer, at.diagnostics, result,
                            nullptr, &failure)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(observer.calls == 0 && at.filler.calls == 0);
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Empty", single, {}, observer, at.diagnostics,
                                 result, nullptr, &failure));
    const TestAsset* asset = Representative(set, at.empty);
    REQUIRE(asset != nullptr && result.states.Size() == 1);
    CHECK(observer.calls == 1 && asset->value == 3 && asset->note.View() == "Kept" &&
          set.Find(at.empty)->dirty && !set.Find(at.empty)->importRecord.IsEmpty() &&
          SameBytes(at.scene.files.Bytes(EmptyFile), before.View()));

    // 저장하지 않은 기록으로 다시 한다.
    REQUIRE(at.scene.PutSource(RockSource, "value=6"));
    AssetReimportOpenResult again(env.allocator);
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Empty", {}, {}, observer, at.diagnostics,
                                 again));
    CHECK(asset->value == 6 && observer.calls == 2);

    const auto apply = [&](const EditorImportState& to) noexcept {
        EditorImportState state(env.allocator);
        CHECK(state.TryAssign(to) && set.SetImportState(at.empty, rocks::Move(state)));
    };
    apply(result.states[0].before);
    CHECK(set.Find(at.empty)->importRecord.IsEmpty());
    // 되돌린 뒤에는 다시 첫 임포트다.
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Empty", single, {}, observer, at.diagnostics,
                                 again));
    apply(result.states[0].before);
    apply(result.states[0].after);
    CHECK(!set.Find(at.empty)->importRecord.IsEmpty());
    REQUIRE(set.Save(at.empty, at.scene.lock, EditorSaveOptions{}));
    auto record =
        ReadImportRecord(env.allocator, at.empty, set.Find(at.empty)->importRecord.View());
    REQUIRE(record);
    CHECK(record.Value().OwnedBy(at.empty) && record.Value().importerId == PlainImporterId &&
          record.Value().sources.Size() == 1);
}

// 이름으로 고른 임포터(7.1절 32의 3.1): 채우는 임포터가 없는 타입에도 처음 넣고, 그 기록이면
// 재임포트하고, 다른 임포터의 기록이면 거부한다.
TEST(AssetFirstImport_NamedImporter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import-named");
    REQUIRE(at.ready);
    at.token.Release();
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(service.New(at.scene.lock, "BaseGameAsset", "/Game/Base", {}, at.diagnostics));
    EditorPackageSet& set = service.Packages();
    REQUIRE(set.Open(at.empty));
    CountingObserver observer;
    AssetReimportOpenResult result(env.allocator);
    const auto run = [&](StringView path, Span<const AssetImportSourceInput> inputs,
                         StringView importer, AssetDiagnosticCode& code) noexcept {
        AssetDiagnostic failure;
        auto done = service.ReimportOpen(at.scene.lock, path, inputs, {}, observer, at.diagnostics,
                                         result, nullptr, &failure, false, importer);
        code = failure.code;
        return done ? ErrorCode::None : done.Error();
    };
    AssetDiagnosticCode code{};
    CHECK(run("/Game/Empty", single, {}, code) == ErrorCode::InvalidArgument);
    CHECK(run("/Game/Empty", single, "NoSuchImporter", code) == ErrorCode::NotFound &&
          code == AssetDiagnosticCode::UnsupportedSourceFormat);
    CHECK(run("/Game/Empty", {}, "TestImporter", code) == ErrorCode::InvalidArgument);
    CHECK(run("/Game/Base", single, "TestImporter", code) == ErrorCode::InvalidArgument &&
          code == AssetDiagnosticCode::TypeMismatch);
    CHECK(observer.calls == 0 && set.Find(at.empty)->importRecord.IsEmpty() &&
          !set.Find(at.empty)->dirty);

    REQUIRE(run("/Game/Empty", single, "TestImporter", code) == ErrorCode::None);
    const TestAsset* asset = Representative(set, at.empty);
    REQUIRE(asset != nullptr);
    CHECK(asset->value == 3 && asset->note.View() == "Kept" && result.newOutputs.IsEmpty() &&
          !set.Find(at.empty)->importRecord.IsEmpty());
    REQUIRE(at.scene.PutSource(RockSource, "value=6"));
    REQUIRE(run("/Game/Empty", {}, "TestImporter", code) == ErrorCode::None);
    CHECK(asset->value == 6);

    auto again = at.scene.importers.Register(at.filler);
    REQUIRE(again);
    const usize calls = observer.calls;
    CHECK(run("/Game/Empty", {}, "Filler", code) == ErrorCode::Unsupported && asset->value == 6 &&
          observer.calls == calls && result.states.IsEmpty() && at.filler.calls == 0);
}

// 저장할 것에서 뺀 새 패키지(7.1절 32의 3.2): 쓰이지 않으면 열린 채 dirty가 꺼지고, 고치거나 다시
// 넣으면 켜진다. 다시 쓰인 것은 결과의 새 출력에 든다. 파일이 있는 패키지는 뺄 수 없다.
TEST(AssetFirstImport_WithdrawnOutput) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import-withdrawn");
    REQUIRE(at.ready && at.scene.PutSource(RockSource, "value=3\noutputs=part"));
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    EditorPackageSet& set = service.Packages();
    REQUIRE(set.Open(at.empty));
    CHECK(set.WithdrawUnsaved(at.empty).Error() == ErrorCode::InvalidArgument &&
          set.WithdrawUnsaved(FixedId(0xDEAD)).Error() == ErrorCode::NotFound &&
          set.RestoreUnsaved(at.empty).Error() == ErrorCode::InvalidArgument &&
          set.RestoreUnsaved(FixedId(0xDEAD)).Error() == ErrorCode::NotFound);

    CountingObserver observer;
    AssetReimportOpenResult result(env.allocator);
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Empty", single, {}, observer, at.diagnostics,
                                 result));
    REQUIRE(result.newOutputs.Size() == 1);
    const AssetId part = result.newOutputs[0];
    REQUIRE(set.Find(part) != nullptr && set.Find(part)->unsaved && set.Find(part)->dirty);
    Array<AssetId> first(env.allocator);
    REQUIRE(set.PendingSaves(at.empty, first) && first.Size() == 1);
    const uint64 generation = set.Find(part)->generation;
    const auto settled = [&set, part]() noexcept {
        return set.SyncReferences() && set.Find(part)->unsaved && !set.Find(part)->dirty;
    };
    REQUIRE(set.WithdrawUnsaved(part));
    // 쓰이는지 보기 전에는 저장할 것이다.
    CHECK(set.Find(part)->withdrawn && set.Find(part)->dirty &&
          set.Find(part)->generation != generation);
    CHECK(settled());
    REQUIRE(set.PendingSaves(at.empty, first));
    CHECK(first.IsEmpty());
    REQUIRE(set.MarkDirty(part));
    CHECK(set.SyncReferences() && set.Find(part)->dirty && set.Find(part)->withdrawnEdited);
    REQUIRE(set.SetDirty(part, false));
    CHECK(settled());
    REQUIRE(set.WithdrawUnsaved(part, true));
    CHECK(set.SyncReferences() && set.Find(part)->dirty);
    REQUIRE(set.RestoreUnsaved(part));
    CHECK(set.SyncReferences() && set.Find(part)->dirty && !set.Find(part)->withdrawn &&
          !set.Find(part)->withdrawnEdited);

    // 이미 있는 출력은 새 출력이 아니다. 빠져 있던 것은 새 출력이다.
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Empty", {}, {}, observer, at.diagnostics,
                                 result));
    CHECK(result.newOutputs.IsEmpty() && result.states.Size() == 2);
    REQUIRE(set.WithdrawUnsaved(part));
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Empty", {}, {}, observer, at.diagnostics,
                                 result));
    CHECK(result.newOutputs.Size() == 1 && result.newOutputs[0] == part && set.Find(part)->dirty &&
          !set.Find(part)->withdrawn);

    // 저장하면 보통의 패키지다.
    REQUIRE(set.WithdrawUnsaved(part));
    REQUIRE(set.Save(part, at.scene.lock, EditorSaveOptions{}));
    CHECK(!set.Find(part)->unsaved && !set.Find(part)->withdrawn && !set.Find(part)->dirty);
}

// 할당이 실패하면 파일과 색인이 그대로이거나, 넣기가 끝까지 됐다.
TEST(AssetFirstImport_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FirstImportScene at(env, sources, "first-import-oom");
    REQUIRE(at.ready);
    const AssetImportSourceInput single[] = {{StringView(), at.source.View()}};
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(at.scene.files.Bytes(EmptyFile)));
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, at.scene.layout, at.scene.Config(env));
        REQUIRE(service.Initialize());
        AssetImportResult result(failing);
        Array<EditorWarning> warnings(failing);
        AssetDiagnostic failure;
        failing.FailOnAttempt(attempt);
        auto done = service.Reimport(at.scene.lock, "/Game/Empty", single, {}, at.diagnostics,
                                     result, &warnings, &failure);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        CHECK(Matches(env, at.scene, service.Index()));
        if (done) {
            CHECK(!SameBytes(at.scene.files.Bytes(EmptyFile), before.View()));
            if (!failed) {
                break;
            }

            // 삼킨 실패다(GC 표·성공 뒤 닫기). 빈 에셋으로 되돌린다.
            at.scene.files.Remove(EmptyFile);
            REQUIRE(at.scene.files.AddFile(EmptyFile, before.View()));
            continue;
        }

        CHECK(done.Error() == ErrorCode::OutOfMemory && failure.code == AssetDiagnosticCode::None &&
              SameBytes(at.scene.files.Bytes(EmptyFile), before.View()));
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_first_import_tests_file
