#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/FindReplace/NameFindState.h"
#include "../Private/FindReplace/NameReplacer.h"
#include "MeshEditorExtensionTestSupport.h"
#include "NameFindTestSupport.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <EditorMaterial/MaterialParameterEditor.h>
#include <Progress/ProgressHub.h>

// Find/Replace가 여러 에셋을 고치는 시험이다(Docs/Design/MeshEditor 17.12절 MX9h3 2–5): 기록 하나와
// 실행 취소, 닫힌 에셋 열기와 닫기, 읽기 전용, 취소, 여러 메시가 함께 쓰는 머티리얼, 기록 실패.
namespace name_replacer_tests_file {

using namespace name_find_test;
using editor::MaterialParameterChange;
using editor::NameFindState;
using editor::NameReplaceOutcome;
using editor::NameReplacer;

namespace {

constexpr uint64 ComboId = 7443;

// 부른 것을 적고 머티리얼을 하나 고치거나, 정한 오류를 돌려주는 파라미터 편집기다.
class RecordingParameters final : public editor::MaterialParameterEditor {
public:
    RecordingParameters(Scene& scene, editor::TransactionHistory& history) noexcept
        : text_(scene.allocator), scene_(scene), names_(*scene.Registry().Names()),
          history_(history) {
    }

    Result<void> Open(AssetId material) noexcept override {
        // 세션은 기록을 열기 전에만 열 수 있다.
        CHECK(material == FixedId(RedId) && history_.OpenId() == 0);
        ++opens;
        return openError == ErrorCode::None ? Result<void>::Success()
                                            : Result<void>::Failure(openError);
    }

    Result<void> Change(AssetId material, Span<const MaterialParameterChange> changes,
                        StringView title) noexcept override {
        CHECK(material == FixedId(RedId) && opens == 1 && history_.OpenId() != 0);
        CHECK(text_.TryAppend(title) && text_.TryAppend(":"));
        for (const MaterialParameterChange& change : changes) {
            const auto from = names_.Acquire(change.from);
            const auto to = names_.Acquire(change.to);
            CHECK(from && text_.TryAppend(" ") && text_.TryAppend(from.Value().View()) &&
                  text_.TryAppend(">") &&
                  (change.to.IsNone() || (to && text_.TryAppend(to.Value().View()))));
        }

        return changeError == ErrorCode::None ? Touch() : Result<void>::Failure(changeError);
    }

    StringView Changes() const noexcept {
        return text_.View();
    }

    uint32 opens = 0;
    ErrorCode openError = ErrorCode::None;
    ErrorCode changeError = ErrorCode::None;

private:
    // 실행 취소 기록에 남는 편집이다.
    Result<void> Touch() noexcept {
        if (auto recorded = history_.RecordObject(scene_.red); !recorded) {
            return recorded;
        }

        auto borrowed = scene_.Registry().ResolveForWrite<Material>(scene_.Access(), scene_.red);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<Material*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        value.Value()->graph.domain = scene_.Intern("Changed");
        return Result<void>::Success();
    }

    String text_;
    Scene& scene_;
    NamePool& names_;
    editor::TransactionHistory& history_;
};

struct ReplacerRig {
    explicit ReplacerRig(editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : history(assets.Base().bodyDoc->History()),
          state(assets.Base().allocator, assets.Packages()), parameters(assets.Base(), history),
          replacer(assets.Base().allocator, {.history = &history,
                                             .packages = &assets.Packages(),
                                             .parameters = &parameters,
                                             .extensions = extensions}) {
    }

    bool Find(StringView find, StringView replace) noexcept {
        return state.SetFind(find) && state.SetReplace(replace) && state.Update();
    }

    bool Shows(StringView find, StringView expected) noexcept {
        return state.SetFind(find) && state.Update() &&
               ShowResults(state.Texts(), state.Results(), expected);
    }

    // 찾은 에셋 가운데 ids를, ids가 비면 모두를 고친다.
    Result<NameReplaceOutcome> Run(Span<const uint64> ids = {}, bool remove = false) noexcept {
        Array<AssetId> chosen(assets.Base().allocator);
        for (const uint64 id : ids) {
            CHECK(chosen.TryPushBack(FixedId(id)));
        }

        for (const NameFindResult& result : state.Results()) {
            CHECK(!ids.IsEmpty() || chosen.TryPushBack(result.id));
        }

        return replacer.Run({.kind = state.Kind(),
                             .settings = state.Settings(),
                             .results = state.Results(),
                             .assets = chosen.View(),
                             .remove = remove});
    }

    bool IsOpen(uint64 id) noexcept {
        return assets.Packages().Find(FixedId(id)) != nullptr;
    }

    bool IsDirty(uint64 id) noexcept {
        const EditorPackageInfo* const info = assets.Packages().Find(FixedId(id));
        return info != nullptr && info->dirty;
    }

    NameScene assets;
    editor::TransactionHistory& history;
    NameFindState state;
    RecordingParameters parameters;
    NameReplacer replacer;
};

bool Is(const Result<NameReplaceOutcome>& done, usize changed, usize failedNames = 0,
        usize failedAssets = 0) noexcept {
    return done && done.Value().changedNames == changed &&
           done.Value().failedNames == failedNames && done.Value().failedAssets == failedAssets &&
           !done.Value().cancelled;
}

// 시험 동안 진행 hub를 켠다. 시계는 읽을 때마다 펌프 간격만큼 가므로 항목 하나가 끝날 때마다 UI
// 펌프가 돈다. 열린 것이 cancelAt에 이르면 그때 취소를 누른다.
struct CancelHub {
    CancelHub(EditorPackageSet& opened, usize openCount) noexcept
        : packages(opened), cancelAt(openCount) {
        ProgressHubSettings settings;
        settings.clock = [](void* context) noexcept {
            auto& now = static_cast<CancelHub*>(context)->now;
            return now += static_cast<uint64>(ProgressUiPumpInterval * 1'000'000'000.0);
        };
        settings.clockContext = this;
        ready = ProgressHub::Get().Initialize(allocator, settings).IsOk();
        ProgressUiPump pump;
        pump.pump = [](void* context) noexcept {
            auto& hub = *static_cast<CancelHub*>(context);
            if (!hub.cancelled && hub.packages.Count() >= hub.cancelAt) {
                hub.cancelled = true;
                ProgressHub::Get().RequestCancelAllTopLevel();
            }
        };
        pump.context = this;
        ready = ready && ProgressHub::Get().SetUiPump(pump).IsOk();
    }

    ~CancelHub() noexcept {
        ProgressHub::Get().ClearUiPump();
        ProgressHub::Get().Shutdown();
    }

    CancelHub(const CancelHub&) = delete;
    CancelHub& operator=(const CancelHub&) = delete;

    SystemAllocator allocator;
    EditorPackageSet& packages;
    usize cancelAt = 0;
    uint64 now = 0;
    bool cancelled = false;
    bool ready = false;
};

} // namespace

// 여러 에셋을 기록 하나로 고친다. 실행 취소 한 번이면 모두 돌아온다.
TEST(NameReplacer_ReplacesInOneRecord) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready);
    rig.state.SetMorphTargets(true);
    REQUIRE(rig.Find("smile", "Grin"));
    const usize records = rig.history.UndoCount();
    CHECK(Is(rig.Run(), 4));
    CHECK(rig.history.UndoCount() == records + 1 &&
          rig.history.NextUndoTitle() == "Replace Curves");
    CHECK(rig.Shows("grin", "Body: Grin_L | Grin; BodySkeleton: Grin; Wave: Grin"));
    CHECK(rig.IsDirty(BodyId) && rig.IsDirty(BodySkeletonId) && rig.IsDirty(WaveId));
    REQUIRE(rig.history.Undo());
    CHECK(rig.Shows("grin", ""));
    CHECK(rig.Shows("smile", "Body: Smile_L | Smile; BodySkeleton: Smile; Wave: Smile"));
    REQUIRE(rig.history.Redo());
    CHECK(rig.Shows("grin", "Body: Grin_L | Grin; BodySkeleton: Grin; Wave: Grin"));
}

// 고른 에셋만 고친다.
TEST(NameReplacer_ReplacesInChosenAssets) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.Find("smile", "Grin"));
    const uint64 chosen[] = {WaveId};
    CHECK(Is(rig.Run(chosen), 1));
    CHECK(rig.Shows("smile", "Body: Smile_L; BodySkeleton: Smile"));
    CHECK(rig.Shows("grin", "Wave: Grin"));
}

TEST(NameReplacer_Removes) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready);
    rig.state.SetMorphTargets(true);
    // 지울 때는 바꿀 글을 보지 않는다.
    REQUIRE(rig.Find("smile", "None"));
    CHECK(Is(rig.Run({}, true), 4));
    CHECK(rig.history.NextUndoTitle() == "Remove Curves" && rig.Shows("smile", ""));
    CHECK(rig.Shows("l", "Body:  | Blink; Wave: Walk"));
    rig.state.SetKind(AnimationNameKind::Notify);
    REQUIRE(rig.Find("step", ""));
    CHECK(Is(rig.Run({}, true), 1));
    CHECK(rig.history.NextUndoTitle() == "Remove Notifies" && rig.Shows("step", ""));
}

// 컴포지션의 커브와 timeStretchCurve가 함께 바뀐다.
TEST(NameReplacer_ReplacesInCompositions) {
    ReplacerRig rig;
    Scene& scene = rig.assets.Base();
    REQUIRE(rig.assets.ready &&
            scene.Create("/Game/Combo", ObjectTypeIdOf<AnimationComposition>(), ComboId));
    const ObjectHandle combo = RepresentativeOf(rig.assets.Packages(), ComboId);
    REQUIRE(rig.assets.morphs.assets.Change<AnimationComposition>(
        combo, [&](AnimationComposition& value) noexcept {
            ClipCurve curve(scene.Registry().ObjectAllocator());
            curve.name = scene.Intern("Smile");
            value.timeStretchCurve = curve.name;
            ClipEvent event;
            event.name = scene.Intern("Step");
            return value.curves.TryPushBack(Move(curve)).IsOk() &&
                   value.events.TryPushBack(Move(event)).IsOk() &&
                   rig.assets.Link(combo, value.skeleton, rig.assets.morphs.assets.skeleton);
        }));
    CHECK(rig.Shows("smile", "Body: Smile_L; BodySkeleton: Smile; Combo: Smile; Wave: Smile"));
    REQUIRE(rig.state.SetReplace("Grin"));
    const uint64 chosen[] = {ComboId};
    CHECK(Is(rig.Run(chosen), 1));
    CHECK(rig.Shows("grin", "Combo: Grin"));
    CHECK(scene.ReadMesh<AnimationComposition>(
        combo, [&scene](const AnimationComposition& value) noexcept {
            return value.timeStretchCurve == scene.Intern("Grin");
        }));
    rig.state.SetKind(AnimationNameKind::Notify);
    CHECK(rig.Shows("step", "Combo: Step; Wave: Step"));
    rig.state.SetKind(AnimationNameKind::SyncMarker);
    CHECK(rig.Shows("foot", "Wave: Foot_L"));
}

// 쓰고 있는 이름으로는 바꾸지 않고 나머지를 고친다.
TEST(NameReplacer_CountsRefusedNames) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.Find("smile", "Walk"));
    WarningCapture capture;
    CHECK(Is(rig.Run(), 2, 1, 1));
    CHECK(capture.Take() == 1);
    CHECK(rig.Shows("walk", "Body: Walk_L; BodySkeleton: Walk; Wave: Walk") &&
          rig.Shows("smile", "Wave: Smile"));
}

// 닫힌 에셋은 열고, 고친 것은 열린 채 남는다.
TEST(NameReplacer_OpensClosedAssets) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.assets.SaveAndClose() && rig.Find("walk", "Run"));
    CHECK(Is(rig.Run(), 1));
    // 스켈레톤은 고치지 않았지만 고친 클립이 가리킨다.
    CHECK(rig.IsOpen(WaveId) && rig.IsDirty(WaveId) && rig.IsOpen(BodySkeletonId) &&
          !rig.IsDirty(BodySkeletonId) && !rig.IsOpen(BodyId));
    CHECK(rig.Shows("run", "Wave: Run"));
    REQUIRE(rig.history.Undo());
    CHECK(rig.Shows("walk", "Wave: Walk"));
}

// 고칠 것이 없었던 에셋은 다시 닫고 기록도 없다.
TEST(NameReplacer_ClosesUnchangedAssets) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.assets.SaveAndClose() && rig.Find("walk", "Smile"));
    const usize records = rig.history.UndoCount();
    CHECK(Is(rig.Run(), 0, 1, 1));
    CHECK(!rig.IsOpen(WaveId) && !rig.IsOpen(BodySkeletonId) && rig.history.UndoCount() == records);
}

// 읽기 전용 에셋은 두고 센다. 나머지는 고친다.
TEST(NameReplacer_LeavesOutReadOnlyAssets) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.assets.Packages().MarkReadOnly(FixedId(WaveId)) &&
            rig.Find("smile", "Grin"));
    WarningCapture capture;
    CHECK(Is(rig.Run(), 2, 1, 1));
    CHECK(capture.Take() == 1);
    CHECK(rig.Shows("grin", "Body: Grin_L; BodySkeleton: Grin") &&
          rig.Shows("smile", "Wave: Smile"));
}

// 여는 동안 취소하면 아무것도 바뀌지 않고, 연 것은 닫는다. 마지막 에셋을 여는 동안의 취소도 같다.
TEST(NameReplacer_ChangesNothingWhenCancelled) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.assets.SaveAndClose());
    const usize before = rig.assets.Packages().Count();
    const usize records = rig.history.UndoCount();
    // 하나를 연 뒤와, 메시가 가리키는 것(스켈레톤과 머티리얼 둘)까지 다섯을 모두 연 뒤다.
    const usize openCounts[] = {1, 5};
    for (const usize openCount : openCounts) {
        REQUIRE(rig.Find("smile", "Grin"));
        const CancelHub hub(rig.assets.Packages(), before + openCount);
        REQUIRE(hub.ready);
        const auto done = rig.Run();
        REQUIRE(done.IsOk() && hub.cancelled);
        CHECK(done.Value().cancelled && done.Value().changedNames == 0 &&
              done.Value().failedNames == 0 && done.Value().failedAssets == 0);
        CHECK(rig.assets.Packages().Count() == before && rig.history.UndoCount() == records);
        CHECK(rig.Shows("smile", "Body: Smile_L; BodySkeleton: Smile; Wave: Smile"));
    }
}

// 두 메시가 함께 쓰는 머티리얼은 한 번만 고친다. 커브만 맞은 것과 한 기록이다.
TEST(NameReplacer_ChangesSharedMaterialsOnce) {
    ReplacerRig rig;
    Scene& scene = rig.assets.Base();
    REQUIRE(rig.assets.ready && rig.assets.morphs.assets.Change<SkeletalMesh>(
                                    scene.rig, [&](SkeletalMesh& mesh) noexcept {
                                        return rig.assets.LinkFirstSlot(scene.rig, mesh, scene.red);
                                    }));
    rig.state.SetMaterials(true);
    REQUIRE(rig.Find("smile", "Grin"));
    CHECK(ShowResults(rig.state.Texts(), rig.state.Results(),
                      "Body: Smile_L |  | SmileGlow; BodySkeleton: Smile; Rig:  |  | SmileGlow; "
                      "Wave: Smile"));
    const usize records = rig.history.UndoCount();
    CHECK(Is(rig.Run(), 4));
    CHECK(rig.parameters.opens == 1 &&
          rig.parameters.Changes() == "Replace Curves: SmileGlow>GrinGlow");
    CHECK(rig.history.UndoCount() == records + 1);
}

// 바뀌는 것이 머티리얼뿐이어도 기록 안에서 고친다.
TEST(NameReplacer_ChangesMaterialsAlone) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready);
    rig.state.SetMaterials(true);
    REQUIRE(rig.Find("glow", ""));
    const usize records = rig.history.UndoCount();
    CHECK(Is(rig.Run({}, true), 1));
    CHECK(rig.parameters.Changes() == "Remove Curves: SmileGlow>" && rig.history.OpenId() == 0);
    CHECK(rig.history.UndoCount() == records + 1 && rig.history.NextUndoTitle() == "Remove Curves");
    CHECK(rig.IsDirty(RedId));
}

// 대소문자만 다른 스칼라 파라미터는 함께 바뀌고, 다른 종류의 파라미터가 쓰는 이름으로는 바꾸지
// 않는다.
TEST(NameReplacer_KeepsMaterialParametersApart) {
    ReplacerRig rig;
    Scene& scene = rig.assets.Base();
    REQUIRE(rig.assets.ready &&
            rig.assets.morphs.assets.Change<Material>(scene.red, [&](Material& value) noexcept {
                return rig.assets.AddScalarParameter(value.graph, "smileglow") &&
                       rig.assets.AddVectorParameter(value.graph, "Tint");
            }));
    rig.state.SetMaterials(true);
    REQUIRE(rig.Find("smileglow", "Tint"));
    WarningCapture capture;
    CHECK(Is(rig.Run(), 0, 1, 1));
    CHECK(capture.Take() == 1 && rig.parameters.Changes().IsEmpty());
    REQUIRE(rig.state.SetReplace("Shine"));
    CHECK(Is(rig.Run(), 1));
    CHECK(rig.parameters.Changes() == "Replace Curves: SmileGlow>Shine");
}

// 머티리얼의 그래프를 열지 못하면 그것만 두고, 고치다 실패하면 모두 되돌린다.
TEST(NameReplacer_RevertsWhenAnAssetFails) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready);
    rig.state.SetMaterials(true);
    REQUIRE(rig.Find("smile", "Grin"));
    const usize records = rig.history.UndoCount();
    rig.parameters.changeError = ErrorCode::InvalidArgument;
    WarningCapture capture;
    CHECK(rig.Run().Error() == ErrorCode::InvalidArgument);
    CHECK(capture.Take() == 1 && rig.history.OpenId() == 0 && rig.history.UndoCount() == records);
    CHECK(rig.Shows("smile", "Body: Smile_L |  | SmileGlow; BodySkeleton: Smile; Wave: Smile"));

    rig.parameters.opens = 0;
    rig.parameters.openError = ErrorCode::NotReady;
    REQUIRE(rig.state.SetReplace("Grin"));
    CHECK(Is(rig.Run(), 3, 1, 1));
    CHECK(capture.Take() == 1);
    CHECK(rig.Shows("grin", "Body: Grin_L; BodySkeleton: Grin; Wave: Grin"));
}

// 다른 편집이 열려 있거나 놓은 뒤에는 에셋을 열지도 않는다.
TEST(NameReplacer_RefusesWhileBusy) {
    ReplacerRig rig;
    REQUIRE(rig.assets.ready && rig.assets.SaveAndClose() && rig.Find("walk", "Run"));
    const auto begun = rig.history.Begin("Other");
    REQUIRE(begun.IsOk());
    CHECK(rig.Run().Error() == ErrorCode::Busy);
    REQUIRE(rig.history.End(begun.Value()));
    rig.replacer.Release();
    CHECK(rig.Run().Error() == ErrorCode::NotReady && !rig.IsOpen(WaveId));
}

// 메시 도구의 변경을 먼저 적용하지 못하면 아무 에셋도 고치지 않는다.
TEST(NameReplacer_MeshEditsComeFirst) {
    SystemAllocator allocator;
    mesh_editor_extension_test::MeshEditGate gate(allocator);
    ReplacerRig rig(&gate.extensions);
    REQUIRE(rig.assets.ready);
    rig.state.SetMorphTargets(true);
    REQUIRE(rig.Find("smile", "Grin"));
    const usize records = rig.history.UndoCount();
    CHECK(rig.Run().Error() == ErrorCode::NotReady);
    CHECK(gate.calls == 1u && rig.history.UndoCount() == records && !rig.IsDirty(BodyId));
    gate.error = ErrorCode::None;
    CHECK(Is(rig.Run(), 4) && gate.calls == 2u);
}

} // namespace name_replacer_tests_file

#endif
