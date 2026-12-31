#include "AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>

// 기록한 출력의 파일을 잃은 에셋의 재임포트 시험이다(Docs/Design/AssetSystem 7.1절 18). 주 출력이
// 그 출력을 Hard로 가리키면 참조가 끊기지만, 재임포트가 출력을 다시 만들고 참조를 다시 쓰므로 막지
// 않는다. 그 밖의 끊긴 참조는 계속 막는다.
using namespace rocks;
namespace asset_reimport_lost_output_tests_file {

using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

namespace {

constexpr StringView LinkedSource = "value=2\noutputs=extra\nreference=extra";

// 쓰기 직전 알림을 모두 받아들인다.
class AcceptingObserver final : public AssetReimportObserver {
public:
    Result<void> OnBeforeWrite(AssetId, ObjectHandle) noexcept override {
        return Result<void>::Success();
    }
};

// 주 출력 `/Game/Rock`이 추가 출력 `/Game/Rock_extra`를 가리키는 임포트를 한 뒤 추가 출력의 파일을
// 지운 장면이다. setting이 있으면 지우기 전에 주 출력에 대입한다. content는 첫 원본이고 `extra`가
// 첫 출력이어야 한다.
struct LostScene {
    LostScene(AssetEnv& env, Sources& sources, const char* tag, StringView setting = {},
              StringView content = LinkedSource) noexcept
        : env(env), scene(env, sources, tag), diagnostics(env.allocator), result(env.allocator) {
        if (!scene.ready || !scene.PutSource(RockSource, content)) {
            return;
        }

        const String source = scene.Absolute(env.allocator, RockSource);
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, source.View()}};
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        if (!service.Initialize() ||
            !service.Import(scene.lock, "/Game/Rock", inputs, {}, {}, diagnostics, result)) {
            return;
        }

        if (result.outputs.IsEmpty()) {
            return;
        }

        rock = result.id;
        lost = result.outputs[0].id;
        if (auto made = service.New(scene.lock, "TestAsset", "/Game/Other", {}, diagnostics)) {
            other = made.Value();
        }

        if (!setting.IsEmpty()) {
            Assignments assignments(env.allocator);
            assignments.Add(setting);
            if (!service.Set(scene.lock, "/Game/Rock", assignments.list.View(), false,
                             diagnostics)) {
                return;
            }
        }

        ready = !other.IsNull() && static_cast<bool>(service.FlushCache(scene.lock));
        scene.files.Remove("Content/Rock_extra.rasset");
    }

    Result<void> Reimport(AssetService& service) noexcept {
        failure = AssetDiagnostic{};
        return service.Reimport(scene.lock, "/Game/Rock", {}, {}, diagnostics, result, nullptr,
                                &failure);
    }

    // 열린 주 출력이 target을 가리키는지다. 둘 다 열려 있어야 한다.
    static bool Points(EditorPackageSet& set, AssetId from, AssetId target) noexcept {
        const TestAsset* asset = Representative(set, from);
        const EditorPackageInfo* info = set.Find(target);
        if (asset == nullptr || info == nullptr) {
            return false;
        }

        auto expected = set.Registry().FindChild(set.Access(), info->package, "");
        return expected && asset->hard.Handle() == expected.Value();
    }

    AssetEnv& env;
    ImportScene scene;
    TextDiagnostics diagnostics;
    AssetImportResult result;
    AssetDiagnostic failure;
    AssetId rock{};
    AssetId lost{};
    AssetId other{};
    bool ready = false;
};

} // namespace

TEST(AssetReimportLostOutput_ComesBack) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-closed");
    REQUIRE(at.ready);
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(at.Reimport(service));
    REQUIRE(at.result.outputs.Size() == 1);
    const AssetId fresh = at.result.outputs[0].id;
    CHECK(at.result.id == at.rock && !(fresh == at.lost) &&
          at.result.outputs[0].path.View() == "/Game/Rock_extra" &&
          at.scene.files.Has("Content/Rock_extra.rasset") && service.Packages().Count() == 0 &&
          Matches(env, at.scene, service.Index()));
    // 저장한 파일의 참조도 새 출력이다. 다음 재임포트는 보통 재임포트다.
    REQUIRE(service.Packages().Open(at.rock));
    CHECK(LostScene::Points(service.Packages(), at.rock, fresh));
    REQUIRE(service.Packages().CloseOpened({}));
    REQUIRE(at.Reimport(service));
    CHECK(at.result.outputs.Size() == 1 && at.result.outputs[0].id == fresh);
}

// 다시 임포트한 원본이 그 출력을 더는 만들지 않으면 임포터가 참조를 비운다. 그 칸은 null로 저장하고
// 알린다.
TEST(AssetReimportLostOutput_MayStayGone) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-gone");
    REQUIRE(at.ready && at.scene.PutSource(RockSource, "value=3"));
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(service.Reimport(at.scene.lock, "/Game/Rock", {}, {}, at.diagnostics, at.result,
                             &warnings, &at.failure));
    CHECK(at.result.outputs.IsEmpty() && !at.scene.files.Has("Content/Rock_extra.rasset"));
    // 열 때 잃은 출력을 뺐다는 것과 참조가 끊긴 것을 알리고, 저장할 때 그 참조를 비웠다고 알린다.
    REQUIRE(warnings.Size() == 3);
    CHECK(warnings[0].kind == EditorWarningKind::ExcludedDependency &&
          warnings[0].diagnostic.asset == at.lost && warnings[0].diagnostic.related == at.rock);
    CHECK(warnings[1].kind == EditorWarningKind::UnresolvedImport &&
          warnings[1].diagnostic.asset == at.rock && warnings[1].diagnostic.related == at.lost);
    CHECK(warnings[2].kind == EditorWarningKind::DroppedUnresolvedImport &&
          warnings[2].diagnostic.asset == at.rock && warnings[2].diagnostic.related == at.lost);
    REQUIRE(service.Packages().Open(at.rock));
    const TestAsset* rock = Representative(service.Packages(), at.rock);
    REQUIRE(rock != nullptr);
    CHECK(rock->value == 3 && rock->hard.Handle().IsNull());
    REQUIRE(service.Packages().CloseOpened({}));
    CHECK(Matches(env, at.scene, service.Index()));
}

// 열린 채 하면 저장은 사용자가 한다. 비운 칸을 다른 끊긴 참조처럼 저장이 묻고, 버리기로 하면
// 저장한다.
TEST(AssetReimportLostOutput_MayStayGoneWhileOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-gone-open");
    REQUIRE(at.ready && at.scene.PutSource(RockSource, "value=3"));
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    EditorPackageSet& set = service.Packages();
    REQUIRE(set.Open(at.rock));
    AcceptingObserver observer;
    AssetReimportOpenResult opened(env.allocator);
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Rock", {}, {}, observer, at.diagnostics,
                                 opened, nullptr, &at.failure));
    CHECK(opened.imported.outputs.IsEmpty());
    auto saved = set.Save(at.rock, at.scene.lock, {}, nullptr, &at.failure);
    CHECK(!saved && at.failure.code == AssetDiagnosticCode::MissingDependency &&
          at.failure.related == at.lost);
    const EditorApprovedDrop drops[] = {{at.rock, at.lost}};
    EditorSaveOptions options;
    options.approvedDrops = drops;
    CHECK(set.Save(at.rock, at.scene.lock, options, nullptr, &at.failure));
    CHECK(Matches(env, at.scene, service.Index()));
}

TEST(AssetReimportLostOutput_ComesBackWhileOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-open");
    REQUIRE(at.ready);
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    EditorPackageSet& set = service.Packages();
    REQUIRE(set.Open(at.rock));
    AcceptingObserver observer;
    AssetReimportOpenResult opened(env.allocator);
    REQUIRE(service.ReimportOpen(at.scene.lock, "/Game/Rock", {}, {}, observer, at.diagnostics,
                                 opened, nullptr, &at.failure));
    REQUIRE(opened.imported.outputs.Size() == 1);
    const AssetId fresh = opened.imported.outputs[0].id;
    CHECK(!(fresh == at.lost) && LostScene::Points(set, at.rock, fresh) &&
          !at.scene.files.Has("Content/Rock_extra.rasset"));
    REQUIRE(set.Save(fresh, at.scene.lock, {}, nullptr, &at.failure));
    REQUIRE(set.Save(at.rock, at.scene.lock, {}, nullptr, &at.failure));
    CHECK(at.scene.files.Has("Content/Rock_extra.rasset") &&
          Matches(env, at.scene, service.Index()));
}

// 임포터가 쓰지 않는 칸이 잃은 출력을 가리키면 다시 만든 뒤에도 끊긴 채다. 다른 출력도 하나도
// 저장하지 않는다.
TEST(AssetReimportLostOutput_LeftoverReferencesSaveNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-kept", "editorRef=/Game/Rock_extra",
                 "value=2\noutputs=extra,fresh\nreference=extra");
    REQUIRE(at.ready &&
            at.scene.PutSource(RockSource, "value=3\noutputs=extra,fresh,more\nreference=extra"));
    Array<uint8> rock(env.allocator);
    Array<uint8> fresh(env.allocator);
    REQUIRE(rock.TryAppend(at.scene.files.Bytes("Content/Rock.rasset")) &&
            fresh.TryAppend(at.scene.files.Bytes("Content/Rock_fresh.rasset")));
    const usize packages = PackageFiles(at.scene);
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    auto done = at.Reimport(service);
    CHECK(!done && done.Error() == ErrorCode::InvalidArgument &&
          at.failure.code == AssetDiagnosticCode::MissingDependency &&
          at.failure.asset == at.rock && at.failure.related == at.lost);
    CHECK(SameBytes(at.scene.files.Bytes("Content/Rock.rasset"), rock.View()) &&
          SameBytes(at.scene.files.Bytes("Content/Rock_fresh.rasset"), fresh.View()) &&
          PackageFiles(at.scene) == packages && service.Packages().Count() == 0);
    CHECK(Matches(env, at.scene, service.Index()));
}

// 기록에서 빠진 출력을 다시 청해 이어받을 때도, 그것이 잃은 출력을 가리키는 것은 막지 않는다.
TEST(AssetReimportLostOutput_AdoptedOutputsMayPointAtLostOnes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportScene scene(env, sources, "lost-adopted");
    REQUIRE(scene.ready &&
            scene.PutSource(RockSource, "value=2\noutputs=extra,fresh\nreference=extra"));
    const String source = scene.Absolute(env.allocator, RockSource);
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, source.View()}};
    TextDiagnostics diagnostics(env.allocator);
    AssetImportResult result(env.allocator);
    AssetId rock{};
    AssetId fresh{};
    {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        REQUIRE(service.Import(scene.lock, "/Game/Rock", inputs, {}, {}, diagnostics, result));
        REQUIRE(result.outputs.Size() == 2);
        rock = result.id;
        fresh = result.outputs[1].id;
        Assignments assignments(env.allocator);
        assignments.Add("editorRef=/Game/Rock_extra");
        REQUIRE(service.Set(scene.lock, "/Game/Rock_fresh", assignments.list.View(), false,
                            diagnostics));
        REQUIRE(service.Packages().CloseOpened({}));
        // fresh가 기록에서 빠진다(파일은 남는다).
        REQUIRE(scene.PutSource(RockSource, LinkedSource));
        REQUIRE(service.Reimport(scene.lock, "/Game/Rock", {}, {}, diagnostics, result));
        REQUIRE(result.outputs.Size() == 1 && service.FlushCache(scene.lock));
    }

    scene.files.Remove("Content/Rock_extra.rasset");
    REQUIRE(scene.PutSource(RockSource, "value=3\noutputs=extra,fresh\nreference=extra"));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(service.Packages().Open(rock));
    AcceptingObserver observer;
    AssetReimportOpenResult opened(env.allocator);
    AssetDiagnostic failure;
    REQUIRE(service.ReimportOpen(scene.lock, "/Game/Rock", {}, {}, observer, diagnostics, opened,
                                 nullptr, &failure));
    REQUIRE(opened.imported.outputs.Size() == 2);
    // 결과는 이어받은 출력이 먼저이고 다시 만든 출력이 뒤다.
    CHECK(opened.imported.outputs[0].key.View() == "fresh" &&
          opened.imported.outputs[0].id == fresh &&
          opened.imported.outputs[1].key.View() == "extra");
}

// 기록 출력이 아닌 에셋을 잃은 것은 임포트가 고칠 수 없다. 임포터를 부르기 전에 막는다.
TEST(AssetReimportLostOutput_OtherLostAssetsAreRefused) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-other", "editorRef=/Game/Other");
    REQUIRE(at.ready);
    at.scene.files.Remove("Content/Other.rasset");
    AssetService service(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(service.Initialize());
    const uint32 calls = at.scene.test.calls;
    const usize packages = PackageFiles(at.scene);
    auto done = at.Reimport(service);
    CHECK(!done && done.Error() == ErrorCode::InvalidArgument &&
          at.failure.code == AssetDiagnosticCode::MissingDependency &&
          at.failure.asset == at.rock && at.failure.related == at.other);
    CHECK(at.scene.test.calls == calls && PackageFiles(at.scene) == packages &&
          service.Packages().Count() == 0);

    // 열린 채 해도 같다.
    REQUIRE(service.Packages().Open(at.rock));
    AcceptingObserver observer;
    AssetReimportOpenResult opened(env.allocator);
    done = service.ReimportOpen(at.scene.lock, "/Game/Rock", {}, {}, observer, at.diagnostics,
                                opened, nullptr, &at.failure);
    CHECK(!done && done.Error() == ErrorCode::InvalidArgument &&
          at.failure.code == AssetDiagnosticCode::MissingDependency &&
          at.failure.related == at.other && at.scene.test.calls == calls);
}

TEST(AssetReimportLostOutput_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    LostScene at(env, sources, "lost-oom");
    REQUIRE(at.ready);
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(at.scene.files.Bytes("Content/Rock.rasset")));
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, at.scene.layout, at.scene.Config(env));
        REQUIRE(service.Initialize());
        failing.FailOnAttempt(attempt);
        auto done = at.Reimport(service);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        if (done) {
            CHECK(at.scene.files.Has("Content/Rock_extra.rasset"));
            if (!failed) {
                break;
            }

            // 삼킨 실패다(GC 표, 성공 뒤 닫기). 처음 상태로 돌린다.
            at.scene.files.Remove("Content/Rock_extra.rasset");
            at.scene.files.Remove("Content/Rock.rasset");
            REQUIRE(at.scene.files.AddFile("Content/Rock.rasset", before.View()));
            continue;
        }

        CHECK(done.Error() == ErrorCode::OutOfMemory &&
              SameBytes(at.scene.files.Bytes("Content/Rock.rasset"), before.View()));
        // 주 출력의 저장이 실패하면 새 출력의 파일은 남을 수 있다.
        at.scene.files.Remove("Content/Rock_extra.rasset");
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_reimport_lost_output_tests_file
