#include "CookProjectTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/FileError.h>
#include <TestSupport/NFailAllocator.h>
#include <ContentHashing/ContentHasher.h>

// 쿠킹 전체 흐름 시험이다(Docs/Design/AssetSystem 10.2절 결정 8·10·11, "A4d 구현 세부" —
// A4d2): 전체 쿠킹 두 번(두 번째는 전부 재사용·같은 매니페스트 byte — 시나리오 13), 부분 쿠킹(바뀐
// 기존 항목과 그것을 Hard로 쓰는 항목만 다시 쿠킹, 나머지 재사용), 기존 매니페스트 없는 부분 쿠킹은
// 전체 쿠킹, 오류 진단이 있으면 게시하지 않음(게시본 불변·보고서는 씀·같은 입력이면 같은 보고서),
// 깨진 기존 매니페스트는 경고 뒤 전체 쿠킹, 요청 거부·읽기 IO 오류, 할당 실패, 처리기 판정 계약을
// 어긴 쿠킹은 게시하지 않음(IG1c1).
using namespace rocks;

bool rocks::cook_project_test::RegisterCookerTypes(AssetEnv& env) noexcept {
    return static_cast<bool>(generated::AssetCooker::RegisterModuleTypes(env.modules));
}

namespace cook_project_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::cook_project_test;

namespace {

// verify 쿠킹이면 Leaf에서 NuggetMismatch로 실패하고(너겟 적중 대조 실패 흉내 — A4e1), 그 밖은
// 기본 Cook이다.
class MismatchProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        if (context.verifyNuggets && context.entry->path.View() == "/Game/Leaf") {
            context.failure->code = AssetDiagnosticCode::NuggetMismatch;
            context.failure->error = ErrorCode::InvalidArgument;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return CookProcessor::Cook(context);
    }
};

// 색인 역방향 Hard 참조자 경로를 유도 키로 쓰고(WriteDerivedKey — MaterialSystem 12.8절 MS3g의
// 사용 대상 유도와 같은 모양) 쿠킹한 에셋 id를 cooked에 기록한다.
class DerivedReferencersProcessor final : public CookProcessor {
public:
    DerivedReferencersProcessor(Allocator& allocator, Array<AssetId>& cooked) noexcept
        : allocator_(&allocator), cooked_(&cooked) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override {
        Array<const AssetIndexEntry*> referencers(*allocator_);
        if (auto listed = index.Referencers(
                entry.id, DependencyKindBit(PackageDependencyKind::Hard), referencers);
            !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        if (referencers.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        writer.WriteList(referencers.Size());
        for (const AssetIndexEntry* referencer : referencers) {
            writer.WriteString(referencer->path.View());
        }

        return Result<bool>::Success(true);
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        if (auto pushed = cooked_->TryPushBack(context.entry->id); !pushed) {
            return pushed;
        }

        return CookProcessor::Cook(context);
    }

private:
    Allocator* allocator_;
    Array<AssetId>* cooked_;
};

// Hero의 Hard 의존 Base를 Skip한다고 답하지만 Cook은 기본(참조를 그대로 쓴다)이다 — 처리기 계약
// 위반 흉내(AssetSystem 10.2절 "IG1c1 개정").
class SkipContractBreaker final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override {
        (void)profile;
        return entry.id == FixedId(HeroId) && dependency.asset == FixedId(BaseId)
                   ? CookDependencyRule::Skip
                   : CookDependencyRule::Default;
    }
};

bool Cooked(const Array<AssetId>& cooked, uint64 id) noexcept {
    for (const AssetId& asset : cooked) {
        if (asset == FixedId(id)) {
            return true;
        }
    }

    return false;
}

bool Same(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool Contains(const String& text, StringView part) noexcept {
    const StringView view = text.View();
    for (usize at = 0; at + part.ByteCount() <= view.ByteCount(); ++at) {
        if (StringView(view.Data() + at, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

} // namespace

// 전체 쿠킹 두 번: 처음은 여덟을 쿠킹해 게시하고 보고서를 쓴다. 두 번째는 전부 재사용하고(쿠킹 0)
// 매니페스트 byte가 같다(시나리오 13 — 결정적 게시).
TEST(CookProject_FullTwiceReuses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-full");
    REQUIRE(scene.ready);
    CookProjectResult result(env.allocator);
    REQUIRE(result.diagnostics.TryPushBack(CookDiagnostic{}));
    REQUIRE(CookProject(env.allocator, scene.Request(), result));
    CHECK(result.published && !result.partial && !result.HasErrors() &&
          result.diagnostics.IsEmpty());
    CHECK(result.targets == 8 && result.cooked == 8 && result.reused == 0 &&
          result.bytesWritten > 0);
    auto manifest = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(manifest);
    CHECK(manifest.Value().entries.Size() == 8 && manifest.Value().profileId.View() == "Windows");
    const String report = scene.ReportText();
    CHECK(Contains(report, "\"published\":true") && Contains(report, "\"cooked\":8") &&
          Contains(report, "\"profile\":\"Windows\"") && Contains(report, "\"diagnostics\":[]"));
    const Array<uint8> first = scene.Copy(Manifest);

    CookProjectResult again(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), again));
    CHECK(again.published && again.cooked == 0 && again.reused == 8 && again.bytesWritten == 0);
    CHECK(Same(scene.files.Bytes(Manifest), first.View()));
    CHECK(Contains(scene.ReportText(), "\"reused\":8"));
}

// 문구(Localization 7.6절 LZ5b2c3a): 같은 문구면 매니페스트 byte가 같고, 문구 하나만 바꾸면 그 행만
// 바뀐다. 문구 파일을 쓰지 못하면 오류로 멈추고 지난 매니페스트와 문구 파일이 그대로다. 오류 진단이
// 있는 쿠킹은 문구 파일도 쓰지 않는다.
TEST(CookProject_Texts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-texts");
    REQUIRE(scene.ready);
    const uint8 english[] = {1, 2, 3, 4};
    const uint8 korean[] = {5, 6, 7};
    const uint8 koreanChanged[] = {5, 6, 8};
    const CookTextFile texts[] = {{"en", english}, {"ko", korean}};
    const CookTextFile changedTexts[] = {{"en", english}, {"ko", koreanChanged}};
    CookProjectRequest request = scene.Request();
    request.texts = texts;
    CookProjectResult full(env.allocator);
    REQUIRE(CookProject(env.allocator, request, full) && full.published);
    CHECK(full.failedText.IsEmpty());
    const Array<uint8> first = scene.Copy(Manifest);
    CookProjectResult again(env.allocator);
    REQUIRE(CookProject(env.allocator, request, again) && again.published);
    CHECK(again.bytesWritten == 0 && Same(scene.files.Bytes(Manifest), first.View()));

    // 에셋은 모두 재사용하므로 옮기기 고장은 문구 파일에만 걸린다. 문구는 바뀌지 않았어도 임시
    // 파일에서 옮겨 놓으므로 첫 언어에서 멈춘다.
    request.texts = changedTexts;
    const usize nodes = scene.files.NodeCount();
    scene.files.faults.move = asset_database_test::MemoryError;
    CookProjectResult refused(env.allocator);
    CHECK(CookProject(env.allocator, request, refused).Error() ==
          FileErrorCode(asset_database_test::MemoryError));
    scene.files.faults.move = {};
    CHECK(!refused.published && refused.failedText.View() == StringView("en"));
    CHECK(Same(scene.files.Bytes(Manifest), first.View()) && scene.files.NodeCount() == nodes);

    auto before = ReadCookedManifest(env.allocator, first.View());
    REQUIRE(before && before.Value().texts.Size() == 2);
    CookProjectResult changed(env.allocator);
    REQUIRE(CookProject(env.allocator, request, changed) && changed.published);
    CHECK(changed.failedText.IsEmpty() && changed.cooked == 0 &&
          changed.bytesWritten == sizeof(koreanChanged));
    auto after = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(after && after.Value().texts.Size() == 2);
    CHECK(after.Value().texts[0].hash == before.Value().texts[0].hash &&
          !(after.Value().texts[1].hash == before.Value().texts[1].hash));
    // 바뀐 행을 되돌리면 나머지 칸은 모두 같다.
    after.Value().texts[1].hash = before.Value().texts[1].hash;
    Array<uint8> restored(env.allocator);
    REQUIRE(WriteCookedManifest(env.allocator, after.Value(), restored));
    CHECK(Same(restored.View(), first.View()));

    const Array<uint8> published = scene.Copy(Manifest);
    scene.files.Remove("Content/Leaf.rasset");
    request.texts = texts;
    CookProjectResult failed(env.allocator);
    REQUIRE(CookProject(env.allocator, request, failed));
    CHECK(!failed.published && failed.HasErrors());
    CHECK(Same(scene.files.Bytes(Manifest), published.View()));
    StringBuilder<256> koreanFile(env.allocator);
    REQUIRE(koreanFile.TryAppend("Saved/Cooked/Windows/") &&
            AppendCookedTextPath(koreanFile, before.Value().texts[1]));
    CHECK(!scene.files.Has(koreanFile.View()));
}

// Sparks 프로그램(SparksRelease 4절): 같은 묶음이면 매니페스트 byte가 같다. 묶음이 바뀌어도 에셋
// 행은 그대로다. 보고서에 행이 있고, 쓰지 못하면 그 구분을 말하며 지난 결과가 그대로다.
TEST(CookProject_ScriptPrograms) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-scripts");
    REQUIRE(scene.ready);
    const uint8 client[] = {1, 2, 3, 4};
    const uint8 server[] = {5, 6, 7};
    const uint8 changedServer[] = {5, 6, 8};
    const CookScriptProgramFile programs[] = {{CookedScriptProgramNoServer, client},
                                              {CookedScriptProgramNoClient, server}};
    const CookScriptProgramFile changedPrograms[] = {{CookedScriptProgramNoServer, client},
                                                     {CookedScriptProgramNoClient, changedServer}};
    CookProjectRequest request = scene.Request();
    CookProjectResult plain(env.allocator);
    REQUIRE(CookProject(env.allocator, request, plain) && plain.published);
    auto bare = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(bare);
    const usize shaders = bare.Value().artifacts.Size();

    request.scriptPrograms = programs;
    CookProjectResult full(env.allocator);
    REQUIRE(CookProject(env.allocator, request, full) && full.published);
    CHECK(full.failedScriptProgram.IsEmpty() && full.cooked == 0 &&
          full.artifacts.Size() == plain.artifacts.Size() + 2);
    const CookArtifactRow& reported = full.artifacts[full.artifacts.Size() - 1];
    CHECK(reported.kind == CookArtifactKind::ScriptProgram &&
          reported.formatId.View() == CookedScriptProgramNoClient &&
          reported.bytes == sizeof(server));
    const Array<uint8> first = scene.Copy(Manifest);
    CookProjectResult again(env.allocator);
    REQUIRE(CookProject(env.allocator, request, again) && again.published);
    CHECK(again.bytesWritten == 0 && Same(scene.files.Bytes(Manifest), first.View()));

    request.scriptPrograms = changedPrograms;
    scene.files.faults.move = asset_database_test::MemoryError;
    CookProjectResult refused(env.allocator);
    CHECK(CookProject(env.allocator, request, refused).Error() ==
          FileErrorCode(asset_database_test::MemoryError));
    scene.files.faults.move = {};
    CHECK(!refused.published && refused.failedScriptProgram.View() == CookedScriptProgramNoServer);
    CHECK(Same(scene.files.Bytes(Manifest), first.View()));

    CookProjectResult changed(env.allocator);
    REQUIRE(CookProject(env.allocator, request, changed) && changed.published);
    CHECK(changed.cooked == 0 && changed.bytesWritten == sizeof(changedServer));
    auto after = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(after && after.Value().artifacts.Size() == shaders + 2);
    // 프로그램 행을 빼면 프로그램 없는 쿠킹과 같은 매니페스트다.
    REQUIRE(after.Value().artifacts.TryRemoveAt(shaders, 2));
    Array<uint8> without(env.allocator);
    Array<uint8> expected(env.allocator);
    REQUIRE(WriteCookedManifest(env.allocator, after.Value(), without) &&
            WriteCookedManifest(env.allocator, bare.Value(), expected));
    CHECK(Same(without.View(), expected.View()));
}

// verify(10.2절 결정 12 — A4e1): 재사용 없이 모든 대상을 쿠킹하고(기본 처리기 — 같은 매니페스트
// byte), 처리기의 대조 실패 NuggetMismatch는 에셋 오류 진단이다(게시하지 않음·보고서 코드).
// verify가 아니면 같은 처리기도 대조하지 않는다(전부 재사용).
TEST(CookProject_VerifyNuggets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-verify");
    REQUIRE(scene.ready);
    CookProjectResult first(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), first));
    REQUIRE(first.published);
    const Array<uint8> manifest = scene.Copy(Manifest);

    CookProjectRequest request = scene.Request();
    request.verifyNuggets = true;
    CookProjectResult verified(env.allocator);
    REQUIRE(CookProject(env.allocator, request, verified));
    CHECK(verified.published && verified.cooked == 8 && verified.reused == 0 &&
          verified.diagnostics.IsEmpty());
    CHECK(Same(scene.files.Bytes(Manifest), manifest.View()));

    MismatchProcessor mismatch;
    CookProcessorTable table(env.allocator, env.types, mismatch);
    request.processors = &table;
    CookProjectResult failed(env.allocator);
    REQUIRE(CookProject(env.allocator, request, failed));
    REQUIRE(failed.diagnostics.Size() == 1);
    CHECK(!failed.published && failed.reused == 0 &&
          failed.diagnostics[0].code == AssetDiagnosticCode::NuggetMismatch &&
          !failed.diagnostics[0].warning &&
          failed.diagnostics[0].error == ErrorCode::InvalidArgument);
    CHECK(Same(scene.files.Bytes(Manifest), manifest.View()));
    CHECK(Contains(scene.ReportText(), "\"code\":\"NuggetMismatch\""));

    request.verifyNuggets = false;
    CookProjectResult plain(env.allocator);
    REQUIRE(CookProject(env.allocator, request, plain));
    CHECK(plain.published && plain.cooked == 0 && plain.reused == 8);
}

// 부분 쿠킹: Leaf 내용을 바꾸고 Hero만 인자로 주면 기존 항목 중 바뀐 Leaf와 그것을 Hard로 쓰는
// Hub만 다시 쿠킹하고 나머지는 재사용한다(10절 — cookKey가 달라진 기존 항목). 병합 호환이 아니면
// 쿠킹 전에 IncompatibleCook으로 끝낸다. 기존 매니페스트가 없으면 부분 쿠킹은 전체 쿠킹이다.
TEST(CookProject_PartialRecooksChanged) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-partial");
    REQUIRE(scene.ready);
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), result) && result.published);
    auto before = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(before);
    const ContentHash oldLeaf = before.Value().Find(FixedId(LeafId))->packageHash;

    // Leaf를 다른 값으로 다시 쓴다(같은 id — target Registry).
    RootRef<Package> package;
    const ObjectHandle leaf = MakeAsset<TestAsset>(*env.target, LeafId, package);
    TestAsset* value = Pointer<TestAsset>(*env.target, leaf);
    REQUIRE(value != nullptr);
    value->value = HeroValue + 1;
    const Array<uint8> changed =
        Write(env.allocator, *env.target, package.Handle(), EditorOptions());
    REQUIRE(!changed.IsEmpty());
    scene.files.Remove("Content/Leaf.rasset");
    REQUIRE(scene.files.AddFile("Content/Leaf.rasset", changed.View()));
    ++scene.files.modifiedShift;
    REQUIRE(scene.index.Rebuild(scene.files, ProjectScene::ReadOptions()));

    const StringView hero[] = {"/Game/Characters/Hero"};
    CookProjectResult partial(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(hero), partial));
    CHECK(partial.published && partial.partial && !partial.HasErrors());
    CHECK(partial.cooked == 2 && partial.reused == 6 && partial.targets == 8);
    auto after = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(after && after.Value().entries.Size() == 8);
    CHECK(!(after.Value().Find(FixedId(LeafId))->packageHash == oldLeaf));
    CHECK(after.Value().Find(FixedId(HeroId))->packageHash ==
          before.Value().Find(FixedId(HeroId))->packageHash);

    // 병합 호환이 아니면(CookSettings가 다름) 쿠킹하지 않고 IncompatibleCook으로 끝낸다 — 게시본
    // 그대로, 보고서는 쓴다.
    const Array<uint8> mergedBytes = scene.Copy(Manifest);
    CookProjectRequest other = scene.Request(hero);
    other.cookSettings =
        ContentHasher::Hash(Span<const uint8>(reinterpret_cast<const uint8*>("X"), 1));
    CookProjectResult incompatible(env.allocator);
    REQUIRE(CookProject(env.allocator, other, incompatible));
    CHECK(!incompatible.published && incompatible.partial && incompatible.cooked == 0 &&
          incompatible.targets == 0);
    REQUIRE(incompatible.diagnostics.Size() == 1);
    CHECK(incompatible.diagnostics[0].code == AssetDiagnosticCode::IncompatibleCook &&
          !incompatible.diagnostics[0].warning);
    CHECK(Same(scene.files.Bytes(Manifest), mergedBytes.View()));
    CHECK(Contains(scene.ReportText(), "\"code\":\"IncompatibleCook\""));

    // 기존 매니페스트가 없으면 인자가 있어도 전체 쿠킹이다.
    AssetEnv freshEnv;
    REQUIRE(freshEnv.Ready());
    ProjectScene fresh(freshEnv, "cook-project-nomanifest");
    REQUIRE(fresh.ready);
    CookProjectResult full(freshEnv.allocator);
    REQUIRE(CookProject(freshEnv.allocator, fresh.Request(hero), full));
    CHECK(full.published && !full.partial && full.cooked == 8);
}

// 부분 쿠킹의 유도 키(MaterialSystem 12.8절 MS3g, MS-T11 확인): 참조자 Hub를 지우고 Hero만 인자로
// 주어도 Hub가 Hard로 쓰던 기존 항목(Leaf 등)은 유도 키가 바뀌어 다시 쿠킹된다 — 기존 매니페스트
// 항목도 뿌리라 키를 다시 계산한다(AddExistingRoots). 유도 키는 대상 자신에만 섞이므로 의존이
// 그대로인 Hero는 재사용이고, Hub는 사라진 항목이다.
TEST(CookProject_PartialRecooksDerivedKey) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-derived");
    REQUIRE(scene.ready);
    Array<AssetId> cooked(env.allocator);
    DerivedReferencersProcessor derived(env.allocator, cooked);
    CookProcessorTable table(env.allocator, env.types, derived);
    CookProjectRequest request = scene.Request();
    request.processors = &table;
    CookProjectResult full(env.allocator);
    REQUIRE(CookProject(env.allocator, request, full) && full.published);
    CHECK(full.cooked == 8);

    scene.files.Remove("Content/Hub.rasset");
    ++scene.files.modifiedShift;
    REQUIRE(scene.index.Rebuild(scene.files, ProjectScene::ReadOptions()));
    cooked.Clear();
    const StringView hero[] = {"/Game/Characters/Hero"};
    CookProjectRequest partialRequest = scene.Request(hero);
    partialRequest.processors = &table;
    CookProjectResult partial(env.allocator);
    REQUIRE(CookProject(env.allocator, partialRequest, partial));
    CHECK(partial.published && partial.partial && !partial.HasErrors());
    CHECK(Cooked(cooked, LeafId) && Cooked(cooked, VillainId) && Cooked(cooked, CycleAId));
    CHECK(!Cooked(cooked, HeroId) && !Cooked(cooked, CycleBId));
    CHECK(partial.cooked == cooked.Size() && partial.cooked + partial.reused == partial.targets);
    auto after = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
    REQUIRE(after);
    CHECK(after.Value().entries.Size() == 7 && after.Value().Find(FixedId(HubId)) == nullptr);
}

// 오류: 키 계산 뒤 사라진 파일(Leaf — 콘텐츠 해시 MissingFile)이 있으면 게시하지 않는다. 게시본은
// 그대로이고 보고서는 published false와 진단을 담는다. 같은 입력이면 같은 보고서 byte다.
TEST(CookProject_ErrorsKeepPublished) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-errors");
    REQUIRE(scene.ready);
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), result) && result.published);
    const Array<uint8> published = scene.Copy(Manifest);
    scene.files.Remove("Content/Leaf.rasset");

    CookProjectResult failed(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), failed));
    CHECK(!failed.published && failed.HasErrors());
    bool missing = false;
    for (const CookDiagnostic& diagnostic : failed.diagnostics) {
        missing = missing || (diagnostic.code == AssetDiagnosticCode::MissingFile &&
                              diagnostic.asset == FixedId(LeafId));
    }

    CHECK(missing);
    CHECK(Same(scene.files.Bytes(Manifest), published.View()));
    const String report = scene.ReportText();
    CHECK(Contains(report, "\"published\":false") && Contains(report, "\"code\":\"MissingFile\"") &&
          Contains(report, "\"level\":\"error\""));
    const Array<uint8> firstReport = scene.Copy(Report);
    CookProjectResult again(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), again));
    CHECK(Same(scene.files.Bytes(Report), firstReport.View()));
}

// 깨진 기존 매니페스트(상한 초과 포함)는 경고(그 진단 코드) 뒤 없는 것으로 보고 전체 쿠킹해
// 게시한다. 요청 거부: 인자 null InvalidArgument(결과 비움)·잠금 아님 InvalidArgument, 기존
// 매니페스트 읽기 IO 오류·보고서 struct 미등록(NotFound)은 그대로다.
TEST(CookProject_CorruptManifestAndRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-rejects");
    REQUIRE(scene.ready);
    const uint8 junk[] = {'J', 'U', 'N', 'K'};
    REQUIRE(scene.files.AddDirectory("Saved") && scene.files.AddDirectory("Saved/Cooked") &&
            scene.files.AddDirectory("Saved/Cooked/Windows") &&
            scene.files.AddFile(Manifest, junk));
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), result));
    CHECK(result.published && result.cooked == 8 && !result.HasErrors());
    REQUIRE(result.diagnostics.Size() == 1);
    CHECK(result.diagnostics[0].warning &&
          result.diagnostics[0].code == AssetDiagnosticCode::CorruptPackage);

    // 상한을 넘는 기존 매니페스트도 깨진 것으로 본다(경고 CorruptPackage / CapacityExceeded 뒤 전체
    // 쿠킹 — 사용자가 지우기 전까지 멈추지 않는다).
    CookProjectRequest limited = scene.Request();
    limited.manifestLimitBytes = 16;
    REQUIRE(CookProject(env.allocator, limited, result));
    CHECK(result.published && !result.HasErrors());
    REQUIRE(result.diagnostics.Size() == 1);
    CHECK(result.diagnostics[0].warning &&
          result.diagnostics[0].code == AssetDiagnosticCode::CorruptPackage &&
          result.diagnostics[0].error == ErrorCode::CapacityExceeded);

    const auto rejects = [&](void (*mutate)(CookProjectRequest&)) noexcept {
        CookProjectRequest request = scene.Request();
        mutate(request);
        return CookProject(env.allocator, request, result).Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.files = nullptr; }));
    CHECK(result.diagnostics.IsEmpty() && !result.published);
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.layout = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.lock = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.index = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.packages = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.types = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.processors = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.profile = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.settings = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.engineContent = nullptr; }));
    CHECK(rejects([](CookProjectRequest& r) noexcept { r.cookLock = nullptr; }));
    // 쿠킹 루트 잠금만 쥐고 에셋 DB 잠금이 없으면 거부한다(잠금 순서 — 10.3.1절 A4f4 2번).
    AssetDatabaseLock unheld;
    CookProjectRequest request = scene.Request();
    request.lock = &unheld;
    CHECK(CookProject(env.allocator, request, result).Error() == ErrorCode::InvalidArgument);
    // 쿠킹 루트 잠금이 없거나 다른 쿠킹 루트(다른 프로필)의 것이면 거부한다.
    CookRootLock noCookLock;
    CookProjectRequest unlocked = scene.Request();
    unlocked.cookLock = &noCookLock;
    CHECK(CookProject(env.allocator, unlocked, result).Error() == ErrorCode::InvalidArgument);
    CookRootLock otherRoot;
    REQUIRE(otherRoot.Acquire(env.allocator, scene.layout.SavedDirectory(), CookRootKind::Game,
                              "Android", 0));
    CookProjectRequest elsewhere = scene.Request();
    elsewhere.cookLock = &otherRoot;
    CHECK(CookProject(env.allocator, elsewhere, result).Error() == ErrorCode::InvalidArgument);

    const Array<uint8> current = scene.Copy(Manifest);
    scene.files.Remove(Manifest);
    REQUIRE(scene.files.AddFile(Manifest, current.View(), MemoryFault::Read));
    CHECK(CookProject(env.allocator, scene.Request(), result).Error() ==
          FileErrorCode(asset_database_test::MemoryError));

    // 보고서 struct가 등록되지 않았으면 보고서 쓰기의 타입 조회 오류(NotFound)다.
    AssetEnv bareEnv;
    REQUIRE(bareEnv.Ready());
    ProjectScene bare(bareEnv, "cook-project-bare", false);
    REQUIRE(bare.ready);
    CookProjectResult bareResult(bareEnv.allocator);
    CHECK(CookProject(bareEnv.allocator, bare.Request(), bareResult).Error() ==
          ErrorCode::NotFound);
}

// 할당 실패: 첫 쿠킹·재사용 쿠킹·깨진 기존 매니페스트(경고)·오류 진단 쿠킹(보고서 진단 줄 포함)의
// 모든 지점에서 OutOfMemory이고(결과 객체도 같은 allocator), 지점을 다 지나면 기준과 같다.
TEST(CookProject_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-oom");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    const uint8 junk[] = {'J', 'U', 'N', 'K'};
    // 0: 첫 쿠킹, 1: 재사용, 2: 깨진 기존 매니페스트(경고), 3: 게시기 경고만(`.staging` 고아 삭제
    // 실패), 4: 대상 경고만(없는 alwaysCook 경로), 5: 병합 호환 아님(부분 — IncompatibleCook),
    // 6: 오류 진단(사라진 파일 — 게시 안 함).
    constexpr int IncompatiblePass = 5;
    constexpr int ErrorPass = 6;
    const StringView heroPath[] = {"/Game/Characters/Hero"};
    const String orphan = [&]() noexcept {
        String name(env.allocator);
        CHECK(name.TryAssign("Saved/Cooked/Windows/.staging/orphan.tmp"));
        return name;
    }();
    for (int pass = 0; pass <= ErrorPass; ++pass) {
        if (pass == 4) {
            scene.files.faults.remove = {};
            scene.files.Remove(orphan.View());
            String nowhere(env.allocator);
            REQUIRE(nowhere.TryAssign("/Game/Nope") &&
                    scene.settings.alwaysCook.TryPushBack(Move(nowhere)));
        }

        if (pass == ErrorPass) {
            scene.files.Remove("Content/Leaf.rasset");
        }

        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            if (pass == 0) {
                scene.files.Remove(Manifest);
            }

            if (pass == 2) {
                scene.files.Remove(Manifest);
                REQUIRE(scene.files.AddFile(Manifest, junk));
            }

            if (pass == 3) {
                scene.files.faults.remove = {};
                scene.files.Remove(orphan.View());
                REQUIRE(scene.files.AddFile(orphan.View(), junk));
                scene.files.faults.remove = asset_database_test::MemoryError;
            }

            CookProjectResult result(failing);
            CookProjectRequest request = scene.Request();
            if (pass == IncompatiblePass) {
                request = scene.Request(heroPath);
                request.cookSettings =
                    ContentHasher::Hash(Span<const uint8>(reinterpret_cast<const uint8*>("X"), 1));
            }

            failing.FailOnAttempt(attempt);
            auto cooked = CookProject(failing, request, result);
            const bool hit = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK(scene.set.Count() == 0);
            if (!hit) {
                REQUIRE(cooked);
                CHECK((pass == ErrorPass || pass == IncompatiblePass) ? !result.published
                                                                      : result.published);
                break;
            }

            CHECK(cooked.Error() == ErrorCode::OutOfMemory);
            ++failures;
        }

        CHECK(failures >= (pass == IncompatiblePass ? 3u : 20u));
    }
}

// 처리기 계약을 어긴 쿠킹은 게시되지 않는다(Docs/Design/AssetSystem 10.2절 "IG1c1 개정"): 시험
// 처리기가 Hero의 Hard 의존 Base를 Skip한다고 답하지만 Cook은 기본이라 참조를 그대로 쓴다 —
// 매니페스트의 Hard 의존이 대상 밖이라 매니페스트 검증이 오류 진단으로 거부하고 게시본은 그대로다.
TEST(CookProject_SkipContractViolation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-skip-contract");
    REQUIRE(scene.ready);
    scene.settings.alwaysCook.Clear();
    String hero(env.allocator);
    REQUIRE(hero.TryAssign("/Game/Characters/Hero") &&
            scene.settings.alwaysCook.TryPushBack(Move(hero)));
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), result) && result.published);
    const Array<uint8> published = scene.Copy(Manifest);

    SkipContractBreaker breaker;
    REQUIRE(scene.processors.Register(IdOf<TestAsset>(), breaker));
    CookProjectResult refused(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), refused));
    CHECK(!refused.published && refused.HasErrors());
    bool dangling = false;
    for (const CookDiagnostic& diagnostic : refused.diagnostics) {
        // 매니페스트 검증의 Hard 대상 거부다(CorruptPackage — 다른 단계의 실패가 아니다).
        dangling = dangling ||
                   (!diagnostic.warning && diagnostic.code == AssetDiagnosticCode::CorruptPackage &&
                    diagnostic.asset == FixedId(HeroId) && diagnostic.related == FixedId(BaseId));
    }

    CHECK(dangling);
    CHECK(Same(scene.files.Bytes(Manifest), published.View()));
}

// 언어별 에셋 판(Docs/Design/Localization 6.5절 "LZ5d2b 구현 규칙"): Leaf의 판 ko·ja를 두고
// cultures = ko로 쿠킹하면 ko 판만 쿠킹하고 매니페스트 짝 테이블이 (Leaf, ko, 판) 한 행이다(ja 판은
// `/Game/` 지정이 품어도 진단 없이 빠진다). Hero만 인자로 준 부분 쿠킹의 병합 뒤에도 같은 행이다.
TEST(CookProject_LocalizedVariantTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-project-localized");
    REQUIRE(scene.ready);
    constexpr uint64 LeafKoId = 2810;
    constexpr uint64 LeafJaId = 2811;
    const uint64 variantIds[] = {LeafKoId, LeafJaId};
    const StringView variantFiles[] = {"Content/Localized/ko/Leaf.rasset",
                                       "Content/Localized/ja/Leaf.rasset"};
    const StringView folders[] = {"Content/Localized", "Content/Localized/ko",
                                  "Content/Localized/ja"};
    for (StringView folder : folders) {
        REQUIRE(scene.files.AddDirectory(folder));
    }

    for (usize index = 0; index < sizeof(variantIds) / sizeof(variantIds[0]); ++index) {
        RootRef<Package> package;
        const ObjectHandle variant = MakeAsset<TestAsset>(*env.target, variantIds[index], package);
        REQUIRE(!variant.IsNull());
        const Array<uint8> bytes =
            Write(env.allocator, *env.target, package.Handle(), EditorOptions());
        REQUIRE(!bytes.IsEmpty() && scene.files.AddFile(variantFiles[index], bytes.View()));
    }

    REQUIRE(scene.index.Rebuild(scene.files, ProjectScene::ReadOptions()));
    String culture(env.allocator);
    REQUIRE(culture.TryAssign("ko") && scene.settings.cultures.TryPushBack(Move(culture)));
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(), result));
    CHECK(result.published && !result.HasErrors() && result.diagnostics.IsEmpty() &&
          result.targets == 9 && result.cooked == 9);
    auto checkTable = [&]() noexcept {
        auto manifest = ReadCookedManifest(env.allocator, scene.files.Bytes(Manifest));
        if (!manifest) {
            return false;
        }

        const CookedManifest& value = manifest.Value();
        return value.entries.Size() == 9 && value.Find(FixedId(LeafJaId)) == nullptr &&
               value.localizedVariants.Size() == 1 &&
               value.localizedVariants[0].source == FixedId(LeafId) &&
               value.localizedVariants[0].variant == FixedId(LeafKoId) &&
               value.localizedVariants[0].culture.View() == "ko";
    };
    CHECK(checkTable());

    const StringView hero[] = {"/Game/Characters/Hero"};
    CookProjectResult partial(env.allocator);
    REQUIRE(CookProject(env.allocator, scene.Request(hero), partial));
    CHECK(partial.published && partial.partial && !partial.HasErrors());
    CHECK(checkTable());
}

} // namespace cook_project_tests_file
