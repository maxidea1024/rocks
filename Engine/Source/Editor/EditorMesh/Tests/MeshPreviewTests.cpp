#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothingState.h"
#include "../Private/Clothing/ClothingTab.h"
#include "../Private/MeshEditorRegistration.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "MeshClothTestSupport.h"
#include "MeshDetailsTestSupport.h"
#include "MeshEditorWindowTestSupport.h"
#include "MeshPreviewTestSupport.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Localization/Loc.h>
#include <Object/ModuleRegistration.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 메시 편집기 미리보기 시험이다(Docs/Design/MeshEditor 13.9절 MX5a — 셸 렌더 없이): 창 상태 규칙,
// 재료가 없을 때 안내 글, 종류마다 장면과 메시 컴포넌트, 창 상태의 LOD가 컴포넌트에 감, 창을
// 놓으면 World와 프레임 갱신이 남지 않음, 툴바 LOD 묶음의 자리·글·메뉴와 다른 편집기의 viewport.
namespace mesh_preview_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using namespace mesh_preview_test;
using editor::MeshEditorRegistration;
using editor::MeshPreviewState;
using editor::MeshSectionRef;

namespace {

// 시험 메시의 LOD 0에서 천에 묶는 섹션이다.
constexpr uint32 BoundSections[] = {1, 2, 3};

// 미리보기 메시 컴포넌트가 가리키는 메시와 고정 LOD다.
struct ShownMesh {
    AssetId mesh{};
    int32 forcedLod = -1;
    uint32 actors = 0;
};

ShownMesh ReadShownMesh(World& world, MeshEditorKind kind) noexcept {
    ShownMesh shown;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (kind == MeshEditorKind::Skeletal) {
            auto component =
                world.With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& value) noexcept {
                    return value.SkeletalMeshComponentHandle();
                });
            if (component) {
                ++shown.actors;
                CHECK(world.With<SkeletalMeshComponent>(
                    component.Value(), [&shown](SkeletalMeshComponent& value) noexcept {
                        shown.mesh = value.GetSkinnedAsset().asset;
                        shown.forcedLod = value.ForcedLodModel();
                    }));
            }

            return;
        }

        auto component = world.With<StaticMeshActor>(actor, [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
        if (component) {
            ++shown.actors;
            CHECK(world.With<StaticMeshComponent>(component.Value(),
                                                  [&shown](StaticMeshComponent& value) noexcept {
                                                      shown.mesh = value.GetStaticMesh().asset;
                                                      shown.forcedLod = value.ForcedLodModel();
                                                  }));
        }
    });
    return shown;
}

// 툴바의 LOD 콤보다. Show 단추 바로 뒤, Options 단추 앞에 있을 때만 준다(구분선은 건너뛴다).
const ui::ToolBarBlock* LodCombo(const ui::ToolBar& bar) noexcept {
    const ui::ToolBarBlock* shown[3] = {};
    usize count = 0;
    for (usize index = 0; index < bar.BlockCount(); ++index) {
        const ui::ToolBarBlock* block = bar.BlockAt(index);
        if (block != nullptr && block->kind != ui::ToolBarBlockKind::Separator) {
            if (count == 3) {
                return nullptr;
            }

            shown[count++] = block;
        }
    }

    const bool placed = count == 3 && ShowsAs(shown[0]->label, "Show") &&
                        shown[1]->kind == ui::ToolBarBlockKind::ComboButton &&
                        ShowsAs(shown[2]->label, "Options");
    return placed ? shown[1] : nullptr;
}

// 콤보 없이 단추 둘만 있는지다.
bool HasNoCombo(const ui::ToolBar& bar) noexcept {
    usize buttons = 0;
    for (usize index = 0; index < bar.BlockCount(); ++index) {
        const ui::ToolBarBlock* block = bar.BlockAt(index);
        if (block == nullptr || block->kind == ui::ToolBarBlockKind::ComboButton) {
            return false;
        }

        buttons += block->kind != ui::ToolBarBlockKind::Separator ? 1 : 0;
    }

    return buttons == 2;
}

constexpr MeshEditorKind PreviewKinds[] = {MeshEditorKind::Static, MeshEditorKind::Skeletal};

} // namespace

// 자동에서 시작하고, 바뀔 때만 알린다. 자동보다 작은 값은 자동이다. 사라진 LOD를 고르고 있었으면
// 자동으로 돌아간다.
TEST(MeshPreviewState_Lod) {
    SystemAllocator allocator;
    MeshPreviewState state(allocator);
    uint32 changes = 0;
    auto handle = state.OnChanged().TryAddLambda([&changes]() noexcept { ++changes; });
    REQUIRE(handle);
    CHECK(state.Lod() == MeshPreviewState::AutoLod);
    state.SetLod(MeshPreviewState::AutoLod);
    state.SetLod(-5);
    CHECK(state.Lod() == MeshPreviewState::AutoLod && changes == 0u);
    state.SetLod(2);
    state.SetLod(2);
    CHECK(state.Lod() == 2 && changes == 1u);
    state.KeepLodBelow(3);
    CHECK(state.Lod() == 2 && changes == 1u);
    state.KeepLodBelow(2);
    CHECK(state.Lod() == MeshPreviewState::AutoLod && changes == 2u);
    state.KeepLodBelow(0);
    CHECK(changes == 2u);
    state.OnChanged().Remove(handle.Value());
    state.SetLod(0);
    CHECK(state.Lod() == 0 && changes == 2u);
}

// 강조와 격리는 섹션끼리·슬롯끼리만 함께 있고, 둘 다 있으면 같은 것이다. 끄기는 그 값만 지운다(UE
// PersonaMeshDetails 6112–6250행).
TEST(MeshPreviewState_MarksExcludeEachOther) {
    SystemAllocator allocator;
    MeshPreviewState state(allocator);
    uint32 changes = 0;
    auto handle = state.OnChanged().TryAddLambda([&changes]() noexcept { ++changes; });
    REQUIRE(handle);
    const MeshSectionRef first{0, 0};
    const MeshSectionRef second{0, 1};

    state.HighlightSection(first);
    state.HighlightSection(first);
    CHECK(state.HighlightedSection() == first && changes == 1u);
    state.IsolateSection(first);
    CHECK(state.HighlightedSection() == first && state.IsolatedSection() == first);
    state.HighlightSection(second);
    CHECK(state.HighlightedSection() == second && !state.IsolatedSection().HasValue());
    state.IsolateSection(first);
    CHECK(state.IsolatedSection() == first && !state.HighlightedSection().HasValue());
    CHECK(changes == 4u);

    state.HighlightSlot(2);
    CHECK(state.HighlightedSlot() == 2u && !state.IsolatedSection().HasValue());
    state.IsolateSlot(2);
    CHECK(state.HighlightedSlot() == 2u && state.IsolatedSlot() == 2u);
    state.IsolateSlot(1);
    CHECK(state.IsolatedSlot() == 1u && !state.HighlightedSlot().HasValue());
    state.HighlightSlot(1);
    state.ClearHighlight();
    CHECK(state.IsolatedSlot() == 1u && !state.HighlightedSlot().HasValue());
    state.ClearIsolate();
    CHECK(!state.IsolatedSlot().HasValue());
    changes = 0;
    state.ClearIsolate();
    state.ClearMarks();
    CHECK(changes == 0u);

    state.HighlightSection(first);
    state.IsolateSection(first);
    state.HighlightSlot(0);
    CHECK(!state.HighlightedSection().HasValue() && !state.IsolatedSection().HasValue());
    state.ClearMarks();
    CHECK(!state.HighlightedSlot().HasValue());
    state.OnChanged().Remove(handle.Value());
}

// 다른 LOD의 섹션을 표시하면 미리보기 LOD가 따라가고, 그리는 LOD가 바뀌면 섹션 표시가 풀린다.
// 자동과 LOD 0은 같은 LOD를 그린다. 슬롯 표시는 LOD와 상관없다.
TEST(MeshPreviewState_MarksFollowLod) {
    SystemAllocator allocator;
    MeshPreviewState state(allocator);
    uint32 changes = 0;
    auto handle = state.OnChanged().TryAddLambda([&changes]() noexcept { ++changes; });
    REQUIRE(handle);
    const MeshSectionRef base{0, 1};
    const MeshSectionRef distant{2, 1};
    state.HighlightSection(base);
    CHECK(state.Lod() == MeshPreviewState::AutoLod);
    state.SetLod(0);
    CHECK(state.HighlightedSection() == base);
    state.IsolateSection(distant);
    CHECK(state.Lod() == 2 && state.DrawnLod() == 2u && state.IsolatedSection() == distant);
    CHECK(changes == 3u);
    state.SetLod(1);
    CHECK(!state.IsolatedSection().HasValue() && changes == 4u);

    state.HighlightSlot(3);
    state.SetLod(2);
    CHECK(state.HighlightedSlot() == 3u);
    // 메시가 바뀌면 없어진 번호를 지운다.
    const uint32 sections[] = {2, 1, 2};
    state.KeepMarksWithin(sections, 4);
    CHECK(state.HighlightedSlot() == 3u);
    state.KeepMarksWithin(sections, 3);
    CHECK(!state.HighlightedSlot().HasValue());
    state.HighlightSection(distant);
    state.KeepMarksWithin(sections, 3);
    CHECK(state.HighlightedSection() == distant);
    state.KeepMarksWithin(Span<const uint32>(sections, 2), 3);
    CHECK(!state.HighlightedSection().HasValue());
    state.HighlightSection({1, 1});
    state.KeepMarksWithin(sections, 3);
    CHECK(!state.HighlightedSection().HasValue());
    state.OnChanged().Remove(handle.Value());
}

// 그릴 수 있는 가장 낮은 LOD가 바뀌면 자동과 그 아래 번호가 그 LOD를 그린다. 그 아래 LOD의 섹션은
// 표시하지 못한다.
TEST(MeshPreviewState_MinimumLod) {
    SystemAllocator allocator;
    MeshPreviewState state(allocator);
    uint32 changes = 0;
    auto handle = state.OnChanged().TryAddLambda([&changes]() noexcept { ++changes; });
    REQUIRE(handle);
    const MeshSectionRef base{0, 1};
    const MeshSectionRef second{1, 1};
    state.HighlightSection(base);
    state.SetMinimumLod(1);
    CHECK(changes == 2u && state.DrawnLod() == 1u && !state.HighlightedSection().HasValue());
    state.SetMinimumLod(1);
    state.HighlightSection(base);
    state.IsolateSection(base);
    state.PickSection(base);
    CHECK(changes == 2u);
    state.IsolateSection(second);
    CHECK(state.Lod() == MeshPreviewState::AutoLod);
    // LOD 0을 골라도 그리는 LOD는 같다.
    state.SetLod(0);
    CHECK(state.DrawnLod() == 1u && state.IsolatedSection() == second);
    state.SetMinimumLod(0);
    CHECK(state.DrawnLod() == 0u && !state.IsolatedSection().HasValue());
    state.OnChanged().Remove(handle.Value());
}

// 자동이 고른 LOD가 바뀌어도 섹션 표시를 남긴다. 그 LOD의 섹션을 누르면 자동 그대로이고, 다른 LOD의
// 섹션을 강조하면 그 LOD로 고정한다.
TEST(MeshPreviewState_AutoLod) {
    SystemAllocator allocator;
    MeshPreviewState state(allocator);
    uint32 changes = 0;
    auto handle = state.OnChanged().TryAddLambda([&changes]() noexcept { ++changes; });
    REQUIRE(handle);
    const MeshSectionRef base{0, 1};
    const MeshSectionRef distant{2, 1};
    state.HighlightSection(base);
    state.SetAutoLod(2);
    CHECK(state.DrawnLod() == 2u && state.HighlightedSection() == base && changes == 1u);
    state.PickSection(distant);
    CHECK(state.Lod() == MeshPreviewState::AutoLod && state.HighlightedSection() == distant);
    state.HighlightSection(base);
    CHECK(state.Lod() == 0 && state.DrawnLod() == 0u && state.HighlightedSection() == base);

    // 자동으로 돌아가면 마지막으로 고른 LOD를 그린다. 최소 LOD보다 낮지 않다.
    state.SetLod(MeshPreviewState::AutoLod);
    CHECK(state.DrawnLod() == 2u && !state.HighlightedSection().HasValue());
    state.SetAutoLod(0);
    state.SetMinimumLod(1);
    CHECK(state.DrawnLod() == 1u);
    state.OnChanged().Remove(handle.Value());
}

// viewport에서 누른 섹션의 강조는 슬롯 강조만 지우고 슬롯 격리와 같은 섹션의 격리는 남긴다.
TEST(MeshPreviewState_PickKeepsIsolation) {
    SystemAllocator allocator;
    MeshPreviewState state(allocator);
    const MeshSectionRef first{0, 0};
    const MeshSectionRef second{0, 1};
    state.HighlightSlot(2);
    state.IsolateSlot(2);
    state.PickSection(first);
    CHECK(state.HighlightedSection() == first && !state.HighlightedSlot().HasValue());
    CHECK(state.IsolatedSlot() == 2u);
    // Details의 체크는 지금처럼 다른 종류의 값을 지운다.
    state.HighlightSection(second);
    CHECK(!state.IsolatedSlot().HasValue());
    state.IsolateSection(second);
    state.PickSection(second);
    CHECK(state.IsolatedSection() == second);
    state.PickSection(first);
    CHECK(!state.IsolatedSection().HasValue() && state.HighlightedSection() == first);
}

// 셸 렌더가 없으면 두 종류 모두 안내 글만 있는 viewport다. LOD를 바꾸고 놓아도 된다.
TEST(MeshPreview_HintWithoutWorlds) {
    Scene scene;
    REQUIRE(scene.ready);
    for (const MeshEditorKind kind : PreviewKinds) {
        PreviewWindow bench(scene, kind, nullptr);
        REQUIRE(bench.window);
        REQUIRE(bench.Viewport() != nullptr);
        CHECK(bench.Viewport()->Hint() == editor::EditorPreviewHint::Unavailable);
        // 정적 메시만 더 가까이까지 그린다.
        CHECK(bench.Viewport()->View().Navigation().Camera().nearPlane ==
              (kind == MeshEditorKind::Static ? 1.0 : editor::EditorViewportDefaultNearPlane));
        CHECK(!bench.window->Preview()->HasScene());
        CHECK(!bench.window->Preview()->ShownLod().HasValue());
        bench.window->PreviewState().SetLod(0);
        bench.window->Release();
        bench.window->PreviewState().SetLod(1);
    }
}

// 종류마다 장면 하나에 그 메시의 Actor 하나가 있고, 창 상태의 LOD는 다음 프레임에 컴포넌트의 고정
// LOD가 된다(자동 0, LOD n은 n + 1). 창을 놓으면 갱신과 World가 남지 않는다.
TEST(MeshPreview_ShowsMeshAndFollowsLod) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    for (const MeshEditorKind kind : PreviewKinds) {
        PreviewWindow bench(scene, kind, &worlds);
        REQUIRE(bench.window && bench.window->Preview()->HasScene());
        // 장면이 먼저, 미리보기가 뒤다(World 갱신 뒤에 LOD를 준다).
        CHECK(worlds.clients.Size() == 2u);
        World& world = *worlds.last;
        worlds.Frame();
        ShownMesh shown = ReadShownMesh(world, kind);
        CHECK(shown.actors == 1u);
        CHECK(shown.mesh == FixedId(kind == MeshEditorKind::Skeletal ? BodyId : BoxId));
        CHECK(shown.forcedLod == 0);

        bench.window->PreviewState().SetLod(1);
        worlds.Frame();
        CHECK(ReadShownMesh(world, kind).forcedLod == 2);
        // 메시가 로드되지 않았으므로 그리는 LOD는 아직 0이다.
        const Optional<int32> drawn = bench.window->Preview()->ShownLod();
        CHECK(drawn.HasValue() && drawn.Value() == 0);
        bench.window->PreviewState().SetLod(MeshPreviewState::AutoLod);
        worlds.Frame();
        CHECK(ReadShownMesh(world, kind).forcedLod == 0);

        bench.window->Release();
        CHECK(worlds.clients.IsEmpty());
        CHECK(!bench.window->Preview()->HasScene());
        bench.window->PreviewState().SetLod(1);
    }

    CHECK(worlds.made == 2u);
}

// 스킨 메시가 그리는 LOD는 고른 LOD를 따르고, 자동으로 돌아오면 화면 크기로 고른 LOD다.
// skinning 결과도 그 LOD의 것이다.
TEST(MeshPreview_SkeletalAutoFollowsScreenSize) {
    constexpr uint32 LodCount = 3;
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, LodCount));
    const auto shows = [&](int32 chosen, int32 expected) noexcept {
        bench.window->PreviewState().SetLod(chosen);
        worlds.Frame();
        const Optional<int32> drawn = bench.window->Preview()->ShownLod();
        return drawn.HasValue() && drawn.Value() == expected;
    };
    CHECK(shows(MeshPreviewState::AutoLod, 0));
    REQUIRE(SelectSkinnedLod(*worlds.last, 1));
    CHECK(shows(MeshPreviewState::AutoLod, 1));
    // 고정한 동안에는 화면 크기를 따르지 않는다.
    CHECK(shows(2, 2));
    REQUIRE(SelectSkinnedLod(*worlds.last, 0));
    CHECK(shows(2, 2));
    CHECK(shows(MeshPreviewState::AutoLod, 0));
    CHECK(shows(1, 1));
}

// 크기가 없는 빈 메시에 화면을 맞춘 뒤 메시에 크기가 생기면 한 번만 다시 맞춘다.
TEST(MeshPreview_FramesAgainWhenEmptyMeshFills) {
    constexpr double FilledRadius = 100.0;
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 0));
    MenuBench shown(scene.allocator, SharedPtr<ui::Element>(bench.window->Docks()));
    EditorPreviewViewport& viewport = *bench.Viewport();
    const auto draw = [&]() noexcept {
        worlds.Frame();
        render::ViewDesc view;
        (void)viewport.FillSceneView(view, render::ViewId{});
        return !viewport.IsFramePending();
    };
    CHECK(viewport.IsFramePending());
    CHECK(draw() && draw());
    CHECK(viewport.Hint() != editor::EditorPreviewHint::Problem);

    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 1, 0, FilledRadius));
    worlds.Frame();
    CHECK(viewport.IsFramePending());
    CHECK(draw());
    worlds.Frame();
    CHECK(!viewport.IsFramePending());
}

// 칠하는 동안 고른 천에 묶인 섹션이 그리는 LOD에서 빠지고, 끄거나 다른 천을 고르면 돌아온다.
TEST(MeshPreview_HidesPaintedClothSections) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(mesh_cloth_test::AddCloths(scene, true));
    REQUIRE(scene.EditBody(mesh_cloth_test::ClothFields, [](SkeletalMesh& mesh) noexcept {
        for (const uint32 section : BoundSections) {
            SkeletalMeshClothBinding binding;
            binding.section = section;
            // 섹션 2만 다른 천(Belt)이다.
            binding.dataIndex = section == 2 ? 1 : 0;
            CHECK(mesh.sourceLods[0].clothBindings.TryPushBack(binding));
        }
    }));
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    REQUIRE(GiveSkinnedLods(*worlds.last, worlds.allocator, 2));
    REQUIRE(SelectSkinnedLod(*worlds.last, 0));
    auto* const render = worlds.last->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(render != nullptr);
    ObjectHandle component;
    worlds.last->ForEachActor([&](ObjectHandle actor) noexcept {
        auto found =
            worlds.last->With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& value) noexcept {
                return value.SkeletalMeshComponentHandle();
            });
        if (found) {
            component = found.Value();
        }
    });
    // 숨은 섹션 수다(first는 첫 번호 — 없으면 지금 값 그대로).
    const auto hidden = [&](uint32 first) noexcept {
        worlds.Frame();
        const Span<const uint32> sections = render->GetEditorSections(component).hiddenSections;
        return sections.IsEmpty() || sections[0] == first ? sections.Size() : ~usize{0};
    };
    CHECK(hidden(0) == 0u);
    bench.window->SetClothPaintActive(true);
    // 천을 고르기 전에는 모두 보인다.
    CHECK(hidden(0) == 0u);
    bench.window->Clothing()->State()->SelectCloth(0);
    const uint64 redraws = bench.Viewport()->View().RedrawChanges();
    CHECK(hidden(1) == 2u && bench.Viewport()->View().RedrawChanges() > redraws);

    // 다른 LOD에는 묶인 섹션이 없다.
    bench.window->PreviewState().SetLod(1);
    CHECK(hidden(0) == 0u);
    bench.window->PreviewState().SetLod(MeshPreviewState::AutoLod);
    CHECK(hidden(1) == 2u);

    // Belt에는 마스크가 없어 칠할 것이 없다. 원래 모습이 보인다.
    bench.window->Clothing()->State()->SelectCloth(1);
    CHECK(hidden(0) == 0u);
    bench.window->Clothing()->State()->SelectCloth(0);
    CHECK(hidden(1) == 2u);
    bench.window->SetClothPaintActive(false);
    CHECK(hidden(0) == 0u);
}

// 미리보기가 프레임 갱신을 받지 못하면 장면을 놓고 실패 글을 보인다. 창은 열린다.
TEST(MeshPreview_SceneFailureShowsProblem) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    // 장면은 등록하고 미리보기는 등록하지 못한다.
    worlds.clientLimit = 1;
    for (const MeshEditorKind kind : PreviewKinds) {
        PreviewWindow bench(scene, kind, &worlds);
        REQUIRE(bench.window && bench.Viewport() != nullptr);
        CHECK(!bench.window->Preview()->HasScene());
        CHECK(worlds.clients.IsEmpty());
        CHECK(bench.Viewport()->Hint() == editor::EditorPreviewHint::Problem);
    }
}

// 툴바 LOD 묶음: View와 Settings 사이에 서고, 글은 고른 LOD다. 메뉴는 자동과 메시의 LOD마다
// 하나이고 고르면 창 상태(Details의 LOD Picker와 같은 값)가 바뀐다. 다른 편집기의 viewport에는
// 없다.
TEST(MeshPreview_ToolBarLodMenu) {
    Scene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.allocator;
    editor::ShellExtensions extensions(allocator);
    editor::AssetKindRegistry kinds(allocator, nullptr);
    editor::EditorCommands commands(allocator);
    editor::MenuRegistry menus(allocator);
    auto details = extensions.RegisterAssetDetails(EmptyDetails(allocator));
    MeshEditorRegistration registration(allocator);
    // 메시 편집기가 EditorViewport의 메뉴보다 먼저 등록돼도 자리는 같다.
    REQUIRE(
        details &&
        registration.Register(
            {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus}, {}));
    auto host = menus.CreateOwner("Host");
    REQUIRE(host);
    REQUIRE(menus.RegisterMenu(host.Value(), editor::EditorPreviewToolbarMenuName,
                               {.kind = editor::MenuKind::ToolBar}));
    for (const StringView section : {StringView(editor::EditorPreviewToolbarViewSection),
                                     StringView(editor::EditorPreviewToolbarSettingsSection)}) {
        REQUIRE(menus.AddEntry(
            host.Value(), editor::EditorPreviewToolbarMenuName, section,
            {.kind = editor::MenuEntryKind::Action,
             .name = section,
             .label = section == editor::EditorPreviewToolbarViewSection
                          ? Text(Invariant("Show"))
                          : Text(Invariant("Options")),
             .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}}));
    }

    editor::AssetEditorArgs args;
    args.details.allocator = &allocator;
    args.details.document = scene.bodyDoc;
    args.details.commands = &scene.commands;
    args.details.object = scene.body;
    args.details.shaper = scene.shaper;
    args.details.assets = &scene.assets.session;
    auto content = extensions.MakeAssetEditor(ObjectTypeIdOf<SkeletalMesh>(), args);
    REQUIRE(content);
    const SharedPtr<MeshEditorWindow> window = registration.FindWindow(content.Value().docks.Get());
    REQUIRE(window);
    auto* viewport = ui::ElementCast<EditorPreviewViewport>(window->Viewport().Get());
    REQUIRE(viewport != nullptr);
    CHECK(registration.FindWindow(viewport) == window);
    // 세부 보기가 없으므로 편집 한 번으로 배치가 메시를 읽게 한다.
    const StringView lodFields[] = {"sourceLods"};
    REQUIRE(scene.EditBody(
        lodFields, [](SkeletalMesh& mesh) noexcept { mesh.sourceLods[1].lodHysteresis = 0.25f; }));
    REQUIRE(window->DetailsLayout()->LodCount() == 3u);

    const auto build = [&](EditorPreviewViewport* shown) noexcept -> SharedPtr<ui::ToolBar> {
        editor::EditorPreviewViewportContext context{.viewport = shown};
        editor::MenuFillContext fill;
        ui::ToolBarBuilder builder(allocator, scene.shaper, {}, ui::ToolBarKind::Slim);
        if (!fill.Add(context) ||
            !menus.FillToolBar(editor::EditorPreviewToolbarMenuName, builder, fill)) {
            return {};
        }

        auto made = builder.MakeToolBar();
        return made ? made.Value() : SharedPtr<ui::ToolBar>{};
    };
    SharedPtr<ui::ToolBar> bar = build(viewport);
    REQUIRE(bar);
    const ui::ToolBarBlock* combo = LodCombo(*bar);
    REQUIRE(combo != nullptr);
    CHECK(ShowsAs(combo->label, "LOD Auto"));
    CHECK(ShowsAs(combo->toolTip, "Set the Level of Detail of the viewport."));
    REQUIRE(combo->fill && combo->fill->IsBound());

    ui::Application app(allocator);
    auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(overlay);
    app.SetRoot(overlay.Value());
    app.BeginFrame();
    {
        Allocator* labels = &allocator;
        auto menu = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = scene.shaper](const Text& text,
                                                const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        REQUIRE(menu);
        window->PreviewState().SetLod(1);
        ui::MenuBuilder builder(menu.Value(), nullptr);
        REQUIRE(combo->fill->Execute(builder));
        auto panel = builder.MakePanel();
        REQUIRE(panel);
        const auto row = [&](StringView label) noexcept {
            return FindPart<ui::MenuRow>(
                panel.Value().Get(),
                [label](const ui::MenuRow& value) noexcept { return value.LabelText() == label; });
        };
        ui::MenuRow* automatic = row("LOD Auto");
        ui::MenuRow* first = row("LOD 1");
        ui::MenuRow* second = row("LOD 2");
        REQUIRE(automatic != nullptr && first != nullptr && second != nullptr);
        CHECK(row("LOD 0") != nullptr && row("LOD 3") == nullptr);
        CHECK(first->CheckKind() == ui::MenuCheckKind::Radio && first->IsChecked());
        CHECK(!automatic->IsChecked() && !second->IsChecked());
        second->Invoke();
        CHECK(window->PreviewState().Lod() == 2);
        CHECK(window->DetailsLayout()->SelectedLod() == 2);
        CHECK(second->IsChecked() && !first->IsChecked());

        // 메뉴가 열린 동안 사라진 LOD는 고르지 않는다.
        REQUIRE(scene.EditBody(
            lodFields, [](SkeletalMesh& mesh) noexcept { CHECK(mesh.sourceLods.TryPopBack()); }));
        CHECK(window->PreviewState().Lod() == MeshPreviewState::AutoLod);
        second->Invoke();
        CHECK(window->PreviewState().Lod() == MeshPreviewState::AutoLod);
    }

    app.SetRoot({});
    app.Shutdown();

    window->DetailsLayout()->SelectLod(1);
    bar = build(viewport);
    REQUIRE(bar);
    combo = LodCombo(*bar);
    CHECK(combo != nullptr && ShowsAs(combo->label, "LOD 1"));

    // 다른 편집기의 viewport와 내용을 놓은 창에는 이 묶음이 없다.
    auto other = SharedPtr<EditorPreviewViewport>::TryMake(allocator, allocator, scene.shaper,
                                                           editor::EditorPreviewViewportArgs{});
    REQUIRE(other);
    bar = build(other.Value().Get());
    CHECK(bar && HasNoCombo(*bar));
    CHECK(!registration.FindWindow(static_cast<const EditorPreviewViewport*>(nullptr)));
    content.Value().release.Execute();
    bar = build(viewport);
    CHECK(bar && HasNoCombo(*bar));
    registration.Release();
}

} // namespace mesh_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
