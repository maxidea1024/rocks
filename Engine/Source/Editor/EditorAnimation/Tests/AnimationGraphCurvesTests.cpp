#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCurvesTestBench.h"

#include <AnimationRuntime/CurveValue.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Platform/PlatformMath.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 창의 Curves 탭이다(Docs/Design/AnimationGraph 27.6절): 목록에 있는 커브, 찾기와 거르기,
// 값 덮기와 풀기, 여럿 고르기, 끌기, 탭을 닫고 가리기, 다른 캐릭터를 따라 하기.
namespace animation_graph_curves_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Filter = AnimationGraphCurveFilter;
using Command = AnimationPreviewCommand;

namespace {

constexpr float ClipWeight = CurvesBench::ClipWeight;

bool IsVisible(const ui::Element* element) noexcept {
    return element != nullptr && element->GetVisibility() == ui::Visibility::Visible;
}

// LOD에 morph가 없는 메시로 바꾼다. m0은 클립에만 있다.
bool LoadBareMesh(CurvesBench& bench) noexcept {
    const auto bare = bench.MakeLoadedMesh();
    if (!bare) {
        return false;
    }

    // 방금 만든 자료라 아직 아무도 읽지 않는다.
    for (SkinnedMeshLodInfo& lod : const_cast<SkinnedMeshShared&>(*bare).lods) {
        lod.morphTargets.Clear();
        lod.morphDriven.Clear();
    }

    return bench.With([&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, bare).IsOk();
    }) && bench.Step() &&
           bench.Step();
}

bool UseOtherSkeleton(CurvesBench& bench) noexcept {
    return bench.EditGraph("skeleton",
                           [&](AnimationGraph& graph, ObjectHandle object) noexcept {
                               EditorPackageSet& packages = bench.assets.Packages();
                               return packages.Registry()
                                   .SetReference(packages.Access(), object, graph.skeleton,
                                                 bench.assets.Asset(OtherSkeletonId))
                                   .IsOk();
                           }) &&
           bench.Step() && bench.Step();
}

} // namespace

// --- 덮은 값 ---

TEST(EditorAnimation_PreviewCurvesModel) {
    SystemAllocator allocator;
    NamePool documentNames(allocator);
    NamePool meshNames(allocator);
    REQUIRE(documentNames.Initialize(NamePoolConfig{}) && meshNames.Initialize(NamePoolConfig{}));
    const auto smile = documentNames.TryIntern("Smile");
    const auto frown = documentNames.TryIntern("Frown");
    // 두 pool의 번호가 어긋나게 한다.
    const auto other = meshNames.TryIntern("Other");
    const auto meshSmile = meshNames.TryIntern("Smile");
    REQUIRE(smile && frown && other && meshSmile);

    AnimationGraphPreviewCurves curves(allocator);
    CHECK(curves.IsEmpty() && !curves.Find(smile.Value()));
    uint64 seen = curves.Revision();
    const auto isChanged = [&]() noexcept {
        const bool changed = curves.Revision() != seen;
        seen = curves.Revision();
        return changed;
    };
    REQUIRE(curves.Set(smile.Value(), 0.5f));
    CHECK(isChanged() && curves.Find(smile.Value()) == Optional<float>(0.5f));
    REQUIRE(curves.Set(smile.Value(), 0.25f) && curves.Set(frown.Value(), -1.0f));
    CHECK(isChanged() && curves.Values().Size() == 2);
    CHECK(curves.Find(smile.Value()) == Optional<float>(0.25f));

    Array<CurveValue> given(allocator);
    REQUIRE(curves.Write(documentNames, meshNames, given) && given.Size() == 2);
    CHECK(given[0].name == meshSmile.Value() && given[0].value == 0.25f);
    CHECK(given[1].value == -1.0f);

    // 쓸 수 없는 값은 앞의 값을 바꾸지 않는다.
    const auto isRefused = [&](Name name, float value) noexcept {
        const Result<void> set = curves.Set(name, value);
        return !set && set.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(isRefused(Name{}, 1.0f));
    CHECK(isRefused(smile.Value(), platform::PlatformMath::QuietNaN<float>()));
    CHECK(isRefused(smile.Value(), platform::PlatformMath::Infinity<float>()));
    CHECK(!isChanged() && curves.Find(smile.Value()) == Optional<float>(0.25f));

    curves.Remove(smile.Value());
    CHECK(isChanged() && !curves.Find(smile.Value()) && curves.Find(frown.Value()));
    curves.Remove(smile.Value());
    CHECK(!isChanged());
    curves.Clear();
    CHECK(isChanged() && curves.IsEmpty());
}

// --- 목록 ---

TEST(EditorAnimation_CurvesListEverySource) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves());
    // 처음에는 캐릭터가 내는 것만 보인다.
    CHECK(bench.Lines().HasFilter(Filter::Active) && bench.Lists({"m0"}));
    CHECK(bench.ShownWeight("m0") == Optional<double>(ClipWeight) && !bench.IsChecked("m0"));
    CHECK(!IsVisible(bench.Lines().EmptyLabel()));

    // 스켈레톤, 메시, LOD의 morph, 캐릭터가 낸 것을 합쳐 이름순으로 보인다.
    REQUIRE(bench.ShowAll());
    CHECK(bench.Lists({"Blink", "m0", "m1", "Smile", "Tint"}));
    CHECK(bench.ShownWeight("Smile") == Optional<double>(0.0));
    REQUIRE(bench.Row("Blink") != nullptr && bench.Row("Tint") != nullptr &&
            bench.Row("m1") != nullptr);
    CHECK(IsVisible(bench.Row("Blink")->MorphTargetIcon()) &&
          !IsVisible(bench.Row("Blink")->MaterialIcon()));
    CHECK(!IsVisible(bench.Row("Tint")->MorphTargetIcon()) &&
          IsVisible(bench.Row("Tint")->MaterialIcon()));
    // 커브로 움직이지 않는 morph에는 표시가 없다.
    CHECK(!IsVisible(bench.Row("m1")->MorphTargetIcon()) &&
          !IsVisible(bench.Row("m1")->MaterialIcon()));

    // 줄이 그대로인 프레임에는 목록을 다시 짓지 않는다.
    const uint64 listed = bench.Panel().State().ListRevision();
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Panel().State().ListRevision() == listed);
}

TEST(EditorAnimation_CurvesSearchAndFilters) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll());
    REQUIRE(bench.SetFilter(Filter::MorphTarget, true));
    CHECK(bench.Lists({"Blink", "Smile"}));
    // 켠 것을 모두 만족하는 커브만 남는다.
    REQUIRE(bench.SetFilter(Filter::Material, true));
    CHECK(bench.Lines().RootCount() == 0 &&
          bench.Lines().EmptyLabel()->GetVisibility() != ui::Visibility::Collapsed);
    REQUIRE(bench.SetFilter(Filter::MorphTarget, false));
    CHECK(bench.Lists({"Tint"}) &&
          bench.Lines().EmptyLabel()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(bench.SetFilter(Filter::Material, false));

    // 대소문자와 앞뒤의 빈칸은 가리지 않는다.
    REQUIRE(bench.Panel().Search()->SetText(" MI ") && bench.Step());
    CHECK(bench.Lists({"Smile"}));
    REQUIRE(bench.Panel().Search()->SetText("") && bench.Step());
    CHECK(bench.Lines().RootCount() == 5);
}

// 덮은 줄은 캐릭터가 내지 않아도 Active에 남는다.
TEST(EditorAnimation_CurvesActiveKeepsOverrides) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll() && bench.Toggle("Tint"));
    REQUIRE(bench.SetFilter(Filter::Active, true));
    CHECK(bench.Lists({"m0", "Tint"}) && bench.Given("Tint") == Optional<float>(0.0f));
    REQUIRE(bench.Toggle("Tint"));
    CHECK(bench.Lists({"m0"}));
}

// 낸 적이 있는 커브는 그만 내도 남고, 스켈레톤을 바꾸면 사라진다.
TEST(EditorAnimation_CurvesRememberEmitted) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll() && LoadBareMesh(bench));
    CHECK(bench.Lists({"Blink", "m0", "Smile", "Tint"}));

    const SoftObjectRef<AnimationGraph> none(bench.screen.allocator);
    REQUIRE(bench.With([&none](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetAnimationGraph(none).IsOk();
    }));
    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.Curve("m0") != nullptr);
    CHECK(!bench.Curve("m0")->isActive && bench.Curve("m0")->isEmitted);
    CHECK(bench.Lists({"Blink", "m0", "Smile", "Tint"}));

    REQUIRE(UseOtherSkeleton(bench));
    CHECK(bench.Curve("m0") == nullptr && bench.Curve("Blink") == nullptr);
}

// 스켈레톤을 바꾼 뒤에도 앞의 메시가 아직 돌고 있다. 그것이 내는 커브는 새 목록에 남지 않는다.
TEST(EditorAnimation_CurvesForgetTheOldSkeleton) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll() && LoadBareMesh(bench));
    REQUIRE(bench.Curve("m0") != nullptr && bench.Curve("m0")->isEmitted);
    REQUIRE(UseOtherSkeleton(bench));
    CHECK(bench.Curve("m0") == nullptr);
}

// --- 값 덮기 ---

TEST(EditorAnimation_CurvesOverrideAndRelease) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves());
    CHECK(bench.Worn("m0") == Optional<float>(ClipWeight));
    CHECK(!bench.Panel().ClearButton()->IsEnabled());

    // 값을 치면 Override가 켜지고 캐릭터가 그 값을 쓴다.
    REQUIRE(bench.Enter("m0", 0.25));
    CHECK(bench.IsChecked("m0") && bench.Given("m0") == Optional<float>(0.25f));
    REQUIRE(bench.Step());
    CHECK(bench.Worn("m0") == Optional<float>(0.25f) &&
          bench.ShownWeight("m0") == Optional<double>(0.25));
    // 덮어도 클립이 내는 커브다.
    CHECK(bench.Curve("m0")->isActive);

    // 풀면 클립의 값으로 돌아온다.
    REQUIRE(bench.Toggle("m0") && bench.Step());
    CHECK(!bench.IsChecked("m0") && !bench.Given("m0"));
    CHECK(bench.Worn("m0") == Optional<float>(ClipWeight) &&
          bench.ShownWeight("m0") == Optional<double>(ClipWeight));

    // Override만 켜면 보이던 값을 덮는다.
    REQUIRE(bench.Toggle("m0"));
    CHECK(bench.Given("m0") == Optional<float>(ClipWeight));
}

// 멈춘 캐릭터에도 바로 닿는다.
TEST(EditorAnimation_CurvesOverrideWhilePaused) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.Run(Command::PlayPause) && bench.Step());
    REQUIRE(bench.Enter("m0", 0.25) && bench.Step());
    CHECK(bench.Worn("m0") == Optional<float>(0.25f));
    REQUIRE(bench.Toggle("m0") && bench.Step());
    CHECK(bench.Worn("m0") == Optional<float>(ClipWeight));
}

TEST(EditorAnimation_CurvesClearOverrides) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll());
    CHECK(!bench.PressClear());
    REQUIRE(bench.Enter("m0", 0.25) && bench.Enter("Smile", 1.0) && bench.Step());
    CHECK(bench.Worn("Smile") == Optional<float>(1.0f));
    REQUIRE(bench.PressClear() && bench.Step() && bench.Step());
    CHECK(bench.Preview().Curves().IsEmpty());
    CHECK(!bench.IsChecked("m0") && !bench.IsChecked("Smile"));
    CHECK(bench.Worn("m0") == Optional<float>(ClipWeight) && !bench.Worn("Smile"));
}

// 메시를 바꿔도 덮은 값이 새 메시에 닿는다.
TEST(EditorAnimation_CurvesOverrideAnotherMesh) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll() && bench.Enter("Smile", 0.5));
    REQUIRE(bench.SetOwnMesh(BearId) && bench.Step() && bench.LoadMesh());
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Given("Smile") == Optional<float>(0.5f) &&
          bench.Worn("Smile") == Optional<float>(0.5f));
}

// --- 여럿 고르기 ---

TEST(EditorAnimation_CurvesChangeSelection) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll());
    REQUIRE(bench.Select("m0") && bench.Select("Smile") && bench.Enter("Smile", 0.5));
    CHECK(bench.Given("m0") == Optional<float>(0.5f) &&
          bench.Given("Smile") == Optional<float>(0.5f) && !bench.Given("Tint"));
    CHECK(bench.IsSelected("m0") && bench.IsSelected("Smile"));

    // 고르지 않은 줄을 바꾸면 그 줄만 고른다.
    REQUIRE(bench.Enter("Tint", 1.0));
    CHECK(bench.Given("Tint") == Optional<float>(1.0f) &&
          bench.Given("m0") == Optional<float>(0.5f));
    CHECK(bench.IsSelected("Tint") && !bench.IsSelected("m0") && !bench.IsSelected("Smile"));

    // Override는 UE처럼 그 줄만 바꾸고 고른 것은 그대로다.
    REQUIRE(bench.Select("m0") && bench.Select("m1") && bench.Toggle("m1"));
    CHECK(bench.Given("m1") == Optional<float>(0.0f) &&
          bench.Given("m0") == Optional<float>(0.5f) &&
          bench.Given("Tint") == Optional<float>(1.0f));
    REQUIRE(bench.Toggle("Tint"));
    CHECK(!bench.Given("Tint") && bench.Given("m1") && bench.Given("m0"));
    REQUIRE(bench.Toggle("Smile"));
    CHECK(!bench.Given("Smile") && bench.IsSelected("m0") && bench.IsSelected("m1") &&
          bench.IsSelected("Tint") && !bench.IsSelected("Smile"));
}

// --- 끌기와 글자 ---

TEST(EditorAnimation_CurvesDrag) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll() && bench.Select("m0") && bench.Select("Smile"));
    REQUIRE(bench.Row("Smile") != nullptr);
    const ui::SpinBox* const spin = bench.Row("Smile")->Weight();
    const Vec2 at = CurvesBench::CenterOf(*spin);
    REQUIRE(bench.StartDrag(at));
    CHECK(spin->IsDragging() && bench.Given("Smile") && *bench.Given("Smile") > 0.0f);
    CHECK(bench.Given("m0") == bench.Given("Smile"));
    // 끄는 동안 프레임이 지나도 칸이 남고, 캐릭터가 따라온다.
    REQUIRE(bench.Step() && bench.Step() && bench.Row("Smile") != nullptr);
    CHECK(bench.Row("Smile")->Weight() == spin && spin->IsDragging());
    CHECK(bench.Worn("Smile") == bench.Given("Smile"));

    // 그만두면 덮지 않은 것으로 돌아간다.
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, at) && bench.Step());
    CHECK(!bench.Given("Smile") && !bench.Given("m0") && !bench.IsChecked("Smile"));
    CHECK(bench.ShownWeight("Smile") == Optional<double>(0.0));

    REQUIRE(bench.Enter("Smile", 0.25) && bench.StartDrag(at));
    CHECK(*bench.Given("Smile") != 0.25f);
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, at) && bench.Step());
    CHECK(bench.Given("Smile") == Optional<float>(0.25f) &&
          bench.ShownWeight("Smile") == Optional<double>(0.25));

    // 놓으면 남는다.
    REQUIRE(bench.StartDrag(at) && bench.screen.Up(at + Vec2{CurvesBench::DragLength, 0}) &&
            bench.Step());
    CHECK(!spin->IsDragging() && bench.Given("Smile") && *bench.Given("Smile") != 0.25f);
    CHECK(bench.IsChecked("Smile"));
}

// 칸을 지나가기만 하거나 Esc로 그만두면 덮지 않는다.
TEST(EditorAnimation_CurvesFocusDoesNotOverride) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.ShowAll());
    REQUIRE(bench.Row("m0") != nullptr && bench.Row("Tint") != nullptr);
    ui::SpinBox& weight = *bench.Row("m0")->Weight();
    ui::SpinBox& other = *bench.Row("Tint")->Weight();
    REQUIRE(bench.screen.app.SetFocus(0, weight) && bench.Step() && weight.IsEditing());
    REQUIRE(bench.screen.app.SetFocus(0, other) && bench.Step());
    CHECK(!weight.IsEditing() && other.IsEditing() && bench.Preview().Curves().IsEmpty());

    // 치는 동안의 휠은 바로 덮고, Esc가 되돌린다.
    ui::PointerEvent wheel{ui::PointerEventType::Wheel, CurvesBench::CenterOf(other)};
    wheel.wheel = 1.0f;
    REQUIRE(bench.screen.app.RoutePointer(wheel) && bench.Step());
    CHECK(bench.Given("Tint") && *bench.Given("Tint") != 0.0f);
    REQUIRE(bench.screen.Key(input::Key::Escape) && bench.Step());
    CHECK(bench.Preview().Curves().IsEmpty() && !bench.IsChecked("Tint") &&
          bench.ShownWeight("Tint") == Optional<double>(0.0));
}

// --- 탭 ---

// 가린 탭은 읽지 않고 덮은 값은 남는다. 닫으면 모두 풀린다.
TEST(EditorAnimation_CurvesTabHiddenAndClosed) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.Enter("m0", 0.25));
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.ActivateTab(AnimationGraphEditorMembersTab) && bench.Settle());
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Panel().NeedsUpdate());
    CHECK(bench.Worn("m0") == Optional<float>(0.25f) &&
          bench.Given("m0") == Optional<float>(0.25f));
    REQUIRE(docks.ActivateTab(AnimationGraphEditorCurvesTab) && bench.Settle() && bench.Step());
    CHECK(!bench.Panel().NeedsUpdate() && bench.IsChecked("m0"));

    REQUIRE(docks.CloseTab(AnimationGraphEditorCurvesTab) && bench.Settle());
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Preview().Curves().IsEmpty() && bench.Worn("m0") == Optional<float>(ClipWeight));
    REQUIRE(bench.OpenCurvesTab());
    CHECK(bench.Lists({"m0"}) && !bench.IsChecked("m0"));
}

// 미리 보기를 놓은 뒤 늦게 온 조작은 버린다.
TEST(EditorAnimation_CurvesEndWithTheWindow) {
    CurvesBench bench;
    REQUIRE(bench.OpenCurves() && bench.Enter("m0", 0.25));
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    window->Release();
    AnimationGraphCurvesPanel& panel = *window->Curves();
    CHECK(panel.State().Curves().IsEmpty() && !panel.NeedsUpdate());
    CHECK(panel.List()->RootCount() == 0 && !panel.List()->CanOverride());
    const Name curve = bench.DocumentName("m0");
    panel.List()->SetOverridden(curve, true);
    panel.List()->BeginWeight(curve);
    panel.List()->ChangeWeight(1.0f);
    panel.List()->RevertWeight();
    panel.List()->EndWeight();
    panel.Update();
    CHECK(panel.List()->RootCount() == 0);
}

// --- 따라 하기 ---

// 대상의 값을 읽기만 한다. 돌아오면 덮은 값이 그대로다.
TEST(EditorAnimation_CurvesFollowIsReadOnly) {
    CurvesBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(2));
    REQUIRE(bench.OpenCurvesTab() && bench.Enter("m0", 0.25) && bench.IsChecked("m0"));

    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(2) && bench.Step());
    REQUIRE(bench.Preview().IsFollowing() && bench.Row("m0") != nullptr);
    CHECK(bench.ShownWeight("m0") == Optional<double>(ClipWeight) && !bench.IsChecked("m0"));
    CHECK(!bench.Lines().CanOverride() && !bench.Row("m0")->Weight()->IsEnabled() &&
          !bench.Row("m0")->Override()->IsEnabled());
    CHECK(!bench.Toggle("m0") && !bench.PressClear());
    CHECK(bench.Given("m0") == Optional<float>(0.25f));

    bench.Control().ChooseTarget(AnimationGraphLiveTargetKind::Preview);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.IsChecked("m0") && bench.ShownWeight("m0") == Optional<double>(0.25) &&
          bench.Row("m0")->Weight()->IsEnabled());
}

} // namespace animation_graph_curves_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
