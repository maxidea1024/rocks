#include "../Private/MaterialEditorCreate.h"
#include "../Private/Apply/MaterialApplyFlow.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "../Private/Preview/MaterialPreview.h"
#include "../Private/Preview/MaterialPreviewToolBar.h"
#include "MaterialFlatTestSupport.h"
#include "MaterialPreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <TestSupport/Test.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 머티리얼 미리보기 시험이다(Docs/Design/MaterialEditor 6.5절 — 셸 렌더 없이): 재료가 없으면
// viewport만, 처음 도형과 슬롯 0의 머티리얼, 도형마다 메시와 회전, 고른 도형은 설정에만, 머티리얼의
// preview.mesh·도메인을 고치고 되돌리면 따라감, 도형 메뉴, Release 뒤 무동작. 메시를 실제로 올리고
// 그리는 것은 셸 self-test가 본다. 메시 끌어 놓기·메시 종류·로드한 메시의 슬롯은
// MaterialPreviewMeshTests.cpp다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_preview_tests_file {

using namespace rocks;
using namespace rocks::material_preview_test;
using editor::EditorPreviewHint;
using editor::MaterialApplyFlow;
using editor::MaterialPreviewNotice;
using editor::MaterialPreviewProblem;
using editor::MaterialPreviewShape;

// 에셋 문서가 없으면 InvalidArgument다. 셸 렌더가 없으면 안내 글을 보이는 viewport만 있고, 도형을
// 골라도 설정만 바뀐다.
TEST(MaterialPreview_BuildsWithoutRenderer) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.preview->Build(AssetEditorArgs{}, bench.preferences).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!bench.preview->Viewport());

    REQUIRE(bench.preview->Build(bench.Args(false), bench.preferences));
    REQUIRE(bench.preview->Viewport());
    CHECK(bench.preview->Scene() == nullptr && bench.worlds.made == 0);
    CHECK(bench.preview->Viewport()->Hint() == EditorPreviewHint::Unavailable);
    bench.preview->Choose({.shape = MaterialPreviewShape::Cube});
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Cube);
    CHECK(bench.preferences.Values().previewShape == MaterialPreviewShape::Cube);
}

// 머티리얼의 preview.mesh를 먼저 보이고 슬롯 0에 편집 중인 머티리얼을 넣는다. 고른 도형은 설정에만
// 남고 머티리얼 문서는 그대로다. Plane만 세운다.
TEST(MaterialPreview_ShowsMaterialOnChosenMesh) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    const uint64 revision = bench.document->Revision();
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    REQUIRE(bench.preview->Scene() != nullptr);
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Mesh);
    CHECK(bench.Mesh() == PreviewMeshA);
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));

    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    CHECK(bench.Mesh() == PreviewMeshB);
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));
    CHECK(bench.preferences.Values().previewMesh == PreviewMeshB);
    CHECK(bench.document->Revision() == revision);

    // 색인이 없으면(셸 에셋 세션 없음) 엔진 도형을 찾지 못해 메시 문제를 보인다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Plane});
    CHECK(bench.Mesh().IsNull());
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Mesh);
    CHECK(bench.preview->Viewport()->Hint() == EditorPreviewHint::Problem);
}

// 편집 중인 값을 따른다: preview.mesh를 고치거나 되돌리면 메시가 바뀌고, 도메인이 Surface가 아니면
// 까닭을 보이고 도형을 숨긴다.
TEST(MaterialPreview_FollowsDocument) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    REQUIRE(bench.worlds.clients == 2);
    REQUIRE(bench.WriteMesh(PreviewMeshB));
    CHECK(bench.Mesh() == PreviewMeshA);
    bench.SceneFrame();
    CHECK(bench.Mesh() == PreviewMeshB);
    REQUIRE(bench.commands.Undo(bench.Header()).status == CommandStatus::Success);
    bench.SceneFrame();
    CHECK(bench.Mesh() == PreviewMeshA);

    // 다른 값을 고치면 툴바에서 고른 메시는 그대로다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    REQUIRE(bench.WriteDomain(MaterialDomain::PostProcess));
    bench.SceneFrame();
    CHECK(bench.Mesh() == PreviewMeshB);
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Domain);
    CHECK(!bench.IsMeshVisible());
    CHECK(bench.preview->Viewport()->Hint() == EditorPreviewHint::Problem);
    REQUIRE(bench.commands.Undo(bench.Header()).status == CommandStatus::Success);
    bench.SceneFrame();
    CHECK(bench.preview->Problem() != MaterialPreviewProblem::Domain);
    CHECK(bench.IsMeshVisible());

    // 비우면 사용자 설정(방금 고른 메시)으로 돌아간다.
    REQUIRE(bench.WriteMesh({}));
    bench.SceneFrame();
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Mesh);
    CHECK(bench.Mesh() == PreviewMeshB);
}

// Live Update를 끄면 그림 위에 알리고, 켜면 사라진다(12.4절). 셸 서비스가 없으면 머티리얼 자체를
// 보인다. 렌더러가 없는 시험이라 가운데 안내 글이 늘 있어, viewport가 보이는 것은 EditorPreview
// 시험이 본다.
TEST(MaterialPreview_TellsLiveUpdateIsOff) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    Allocator& allocator = bench.env.allocator;
    auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
    REQUIRE(flow);
    REQUIRE(flow.Value()->Start(
        {.material = FixedId(PreviewMaterialId), .preferences = &bench.preferences}));
    REQUIRE(
        bench.preview->Build(bench.Args(), bench.preferences, {.applying = flow.Value().Get()}));
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));
    bench.SceneFrame();
    CHECK(bench.preview->Notice() == MaterialPreviewNotice::None);
    flow.Value()->SetLive(false);
    bench.SceneFrame();
    CHECK(bench.preview->Notice() == MaterialPreviewNotice::LiveUpdateOff);
    flow.Value()->SetLive(true);
    bench.SceneFrame();
    CHECK(bench.preview->Notice() == MaterialPreviewNotice::None);
    // 미리보기가 흐름을 빌리므로 먼저 놓는다.
    bench.preview->Release();
    flow.Value()->Stop();
}

// StaticMesh 입력을 선언하지 않은 머티리얼은 보이는 정적 메시를 미리보기 에셋에 알려 셰이더를
// 만들게 한다. 선언하면 알리지 않는다(12.5절 MED38).
TEST(MaterialPreview_AddsTheInputOfTheShownMesh) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    Allocator& allocator = bench.env.allocator;
    auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
    REQUIRE(flow);
    REQUIRE(flow.Value()->Start(
        {.material = FixedId(PreviewMaterialId), .preferences = &bench.preferences}));
    REQUIRE(
        bench.preview->Build(bench.Args(), bench.preferences, {.applying = flow.Value().Get()}));
    CHECK(flow.Value()->ShownOn() == PreviewMeshA);

    // 다른 메시로 바꾸면 그 메시다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    CHECK(flow.Value()->ShownOn() == PreviewMeshB);

    ObjectRegistry& objects = bench.set->Registry();
    auto name = objects.Names()->TryIntern(material::StaticMeshVertexInputName);
    REQUIRE(name);
    REQUIRE(asset_test::WithBorrow<Material>(
        objects, bench.Edited(), [&name](Material& value) noexcept {
            return material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    REQUIRE(bench.WriteDomain(MaterialDomain::PostProcess));
    bench.SceneFrame();
    CHECK(flow.Value()->ShownOn().IsNull());
    bench.preview->Release();
    flow.Value()->Stop();
}

// UI 도메인은 평면 화면이고 그동안 메시는 숨는다. Live Update를 끄면 편집한 도메인이 아니라 화면에
// 있는 판의 도메인을 따른다(12.5c절 MED54).
TEST(MaterialPreview_SwitchesToTheFlatScreen) {
    MaterialBench bench;
    Allocator& allocator = bench.env.allocator;
    material_flat_test::FlatFakes fakes(allocator);
    auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA) && fakes.ok && flow);
    REQUIRE(flow.Value()->Start(
        {.material = FixedId(PreviewMaterialId), .preferences = &bench.preferences}));
    REQUIRE(fakes.materials->Finish(MaterialDomain::Surface));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences,
                                 {.applying = flow.Value().Get(), .flat = fakes.Services()}));
    editor::EditorPreviewViewport& viewport = *bench.preview->Viewport();
    CHECK(bench.preview->Flat() && !bench.preview->IsFlatShown() && bench.IsMeshVisible());
    CHECK(fakes.materials->held == 0);

    // 새 판이 올 때까지 준비 중이다.
    REQUIRE(bench.WriteDomain(MaterialDomain::UserInterface));
    bench.SceneFrame();
    CHECK(bench.preview->IsFlatShown() && viewport.IsReplacementShown());
    CHECK(!bench.IsMeshVisible() && viewport.Hint() == EditorPreviewHint::Preparing);
    // 그림과 자원은 UI를 그리기 전의 Update에서만 바뀐다.
    CHECK(fakes.materials->held == 0 && bench.preview->NeedsFrames());
    bench.preview->Update();
    CHECK(fakes.materials->held == 1);
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface));
    bench.SceneFrame();
    CHECK(!bench.preview->Flat()->Image()->Brush());
    bench.preview->Update();
    bench.SceneFrame();
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::None);
    CHECK(viewport.Hint() == EditorPreviewHint::None && bench.preview->Flat()->Image()->Brush());

    // 노드를 보아도 UI 머티리얼이다.
    bench.preview->SetViewedNode(Guid{0x4d53, 2}, Invariant("Previewing: Add"));
    CHECK(bench.preview->IsFlatShown() && viewport.IsBannerShown());
    bench.preview->SetViewedNode({}, Text());

    flow.Value()->SetLive(false);
    REQUIRE(bench.WriteDomain(MaterialDomain::Surface));
    bench.SceneFrame();
    CHECK(bench.preview->IsFlatShown() && viewport.IsNoticeShown());
    REQUIRE(fakes.materials->Finish(MaterialDomain::Surface));
    bench.SceneFrame();
    CHECK(!bench.preview->IsFlatShown() && !viewport.IsReplacementShown());
    CHECK(bench.IsMeshVisible() && fakes.renderer.LiveMaterials() == 1);
    CHECK(bench.preview->NeedsFrames());
    bench.preview->Update();
    CHECK(fakes.materials->held == 0 && fakes.renderer.LiveMaterials() == 0);
    CHECK(!bench.preview->NeedsFrames());

    flow.Value()->SetLive(true);
    REQUIRE(bench.WriteDomain(MaterialDomain::UserInterface));
    bench.SceneFrame();
    CHECK(bench.preview->IsFlatShown());
    REQUIRE(bench.WriteDomain(MaterialDomain::PostProcess));
    bench.SceneFrame();
    CHECK(!bench.preview->IsFlatShown() && !bench.IsMeshVisible());
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Domain);

    bench.preview->Release();
    CHECK(fakes.IsClean());
    flow.Value()->Stop();
}

// 노드 하나를 보는 동안에는 메시에 쓸 수 없는 도메인도 보인다. Post Process는 노드도 그 도메인이라
// 그대로 보이지 않는다(12.5b절 MED49). 평면 화면을 만들 수 없는 실행이면 UI 도메인은 문제다. 띠는
// 멈추면 사라진다.
TEST(MaterialPreview_ViewedNodeDomain) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    REQUIRE(bench.WriteDomain(MaterialDomain::LightFunction));
    bench.SceneFrame();
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Domain);
    const Guid node{0x4d53, 1};
    bench.preview->SetViewedNode(node, Invariant("Previewing: Add"));
    CHECK(bench.preview->Problem() != MaterialPreviewProblem::Domain);
    CHECK(bench.IsMeshVisible() && bench.preview->Viewport()->IsBannerShown());

    REQUIRE(bench.WriteDomain(MaterialDomain::UserInterface));
    bench.SceneFrame();
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Material);
    CHECK(!bench.IsMeshVisible());
    REQUIRE(bench.WriteDomain(MaterialDomain::PostProcess));
    bench.SceneFrame();
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Domain);
    REQUIRE(bench.WriteDomain(MaterialDomain::LightFunction));
    bench.SceneFrame();
    CHECK(bench.IsMeshVisible());

    bench.preview->SetViewedNode({}, Text());
    CHECK(bench.preview->Problem() == MaterialPreviewProblem::Domain);
    CHECK(!bench.IsMeshVisible() && !bench.preview->Viewport()->IsBannerShown());

    // 놓은 뒤에는 아무 일도 없다.
    bench.preview->Release();
    bench.preview->SetViewedNode(node, Invariant("Previewing: Add"));
    CHECK(!bench.preview->Viewport()->IsBannerShown());
}

// 메뉴는 도형 다섯(라디오)과 "Mesh...", Material Slots 하위 메뉴다. 고르면 체크가 옮겨 가고, 에셋
// 선택기를 만들 셸 서비스가 없으면 하위 메뉴가 꺼진다. 미리보기를 놓은 뒤에는 아무 일도 없다.
TEST(MaterialPreview_Menu) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.preview->Build(bench.Args(false), bench.preferences));
    const SharedPtr<ui::MenuPanel> panel = bench.MakeMenu();
    REQUIRE(panel);
    ui::MenuRow* rows[8] = {};
    REQUIRE(CollectRows(*panel, rows) == 7);
    CHECK(rows[0]->IsChecked() && !rows[3]->IsChecked());
    for (usize index = 0; index < 6; ++index) {
        CHECK(rows[index]->CheckKind() == ui::MenuCheckKind::Radio);
        CHECK(rows[index]->HasSubMenu() == (index == 5));
        CHECK(rows[index]->IsEnabled() == (index != 5));
    }

    // 메시를 로드하기 전에는 슬롯이 없다.
    CHECK(rows[6]->HasSubMenu() && !rows[6]->IsEnabled());

    rows[3]->Invoke();
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Cube);
    CHECK(!rows[0]->IsChecked() && rows[3]->IsChecked());

    bench.preview->Release();
    rows[1]->Invoke();
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Cube);
    CHECK(bench.preferences.Values().previewShape == MaterialPreviewShape::Cube);
}

// 처음에는 0번 슬롯만 편집 중인 머티리얼이다. 끄면 메시의 원래 머티리얼로 돌아가고, 고른 슬롯은
// 설정에 남아 다음 창이 쓴다. 모두 켜고 끄기는 지금 메시에 있는 슬롯만 바꾼다.
TEST(MaterialPreview_ChosenSlots) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preferences.SetPreviewSlots(0b101));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    CHECK(bench.preview->IsSlotShown(0) && !bench.preview->IsSlotShown(1) &&
          bench.preview->IsSlotShown(2));
    CHECK(!bench.preview->IsSlotShown(64));
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));

    bench.preview->ShowSlot(0, false);
    CHECK(bench.SlotMaterial().IsNull());
    CHECK(bench.preferences.Values().previewSlots == 0b100);
    bench.preview->ShowSlot(1, true);
    CHECK(bench.preferences.Values().previewSlots == 0b110);
    // 도형을 바꿔도 고른 번호는 그대로다.
    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = PreviewMeshB});
    CHECK(bench.SlotMaterial().IsNull());
    bench.preview->ShowSlot(0, true);
    CHECK(bench.SlotMaterial() == FixedId(PreviewMaterialId));

    // 로드하지 않은 메시는 슬롯이 없어 바뀔 것도 없다.
    CHECK(bench.preview->SlotCount() == 0);
    bench.preview->ShowAllSlots(false);
    CHECK(bench.preferences.Values().previewSlots == 0b111);
    bench.preview->Release();
    bench.preview->ShowSlot(0, false);
    CHECK(bench.preferences.Values().previewSlots == 0b111);
}

// 놓으면 장면과 프레임 갱신이 사라지고 두 번 불러도 된다. viewport 요소는 남는다.
TEST(MaterialPreview_ReleaseTwice) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.preview->Build(bench.Args(), bench.preferences));
    CHECK(bench.worlds.clients == 2);
    bench.preview->Release();
    CHECK(bench.worlds.clients == 0);
    CHECK(bench.preview->Scene() == nullptr && bench.preview->Viewport());
    bench.preview->Release();
    bench.preview->Choose({.shape = MaterialPreviewShape::Cube});
    CHECK(bench.preferences.Values().previewShape == MaterialPreviewShape::Sphere);
}

// 새 머티리얼은 정점 입력 StaticMesh를 켠 채 만들어진다(5.8절 — 없으면 셰이더가 하나도 컴파일되지
// 않아 미리보기가 기본 머티리얼로 남는다).
TEST(MaterialEditor_NewMaterialCompilesForStaticMeshes) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    ObjectRegistry& objects = bench.set->Registry();
    MaterialCookCatalog catalog(bench.env.allocator, *objects.Names());
    REQUIRE(catalog.Initialize());
    AssetDiagnostic failure;
    const editor::AssetCreateInitArgs args{.asset = FixedId(PreviewMaterialId),
                                           .object = bench.Edited(),
                                           .packages = *bench.set,
                                           .failure = &failure};
    REQUIRE(editor::FillNewMaterial(catalog.Registry(), args));
    auto name = objects.Names()->TryIntern(material::StaticMeshVertexInputName);
    REQUIRE(name);
    auto borrowed = objects.Resolve<Material>(bench.set->Access(), bench.Edited());
    REQUIRE(borrowed && borrowed.Value().Get());
    const Material& made = *borrowed.Value().Get().Value();
    CHECK(made.usage.vertexInputs.Size() == 1);
    CHECK(material::ContainsVertexInput(made.usage, name.Value()));
}

} // namespace material_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
