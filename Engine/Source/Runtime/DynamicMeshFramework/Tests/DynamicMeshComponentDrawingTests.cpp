// 편집 메시 컴포넌트가 장면에 그려지는 시험이다(Docs/Design/DynamicMesh 6.4·6.7절).
#include "../../WorldIntegration/Tests/EngineContentTestSupport.h"
#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "DynamicMeshComponentTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Material/EngineMaterialIds.h>
#include <Object/EditObjects.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace dynamic_mesh_component_drawing_tests_file {

using namespace dynamic_mesh_component_test;
using namespace rocks::test::render_scene_test_support;

constexpr AssetId ToolMaterial{Guid{0x44594e4d44524157ull, 1}};
constexpr AssetId SelectionMaterial{Guid{0x44594e4d44524157ull, 2}};

Result<void> Done() noexcept {
    return Result<void>::Success();
}

// 네 삼각형의 띠다. 삼각형 1은 머티리얼 5를 쓰고 나머지는 0이다.
Result<void> BuildStrip(DynamicMesh& mesh) noexcept {
    BuildGrid(mesh, 2, 1);
    CHECK(mesh.Attributes().EnableMaterialIds());
    CHECK(mesh.Attributes().MaterialIds()->Set(1, 5) == MeshEditStatus::Ok);
    return Done();
}

Result<void> Raise(DynamicMesh& mesh) noexcept {
    CHECK(mesh.SetPosition(0, Vec3d(0.0, 0.0, 7.0)) == MeshEditStatus::Ok);
    return Done();
}

// 렌더 장면이 있는 World와 원점의 편집 메시 컴포넌트 하나다.
struct DrawBench {
    bool Begin() noexcept {
        for (const AssetId asset :
             {MaterialAsset, ToolMaterial, SelectionMaterial, EngineVertexColorMaterialId}) {
            rig.resources.Ensure(asset).state = MaterialRenderState::Ready;
        }

        if (!RegisterDynamicMeshFrameworkTypes(rig.modules) || !rig.Begin()) {
            return false;
        }

        auto spawned = rig.world->SpawnActor<SceneActor>();
        if (!spawned) {
            return false;
        }

        auto added = rig.world->AddComponent<DynamicMeshComponent>(spawned.Value());
        if (!added) {
            return false;
        }

        component = added.Value();
        return Prime(rig);
    }

    template <class Change>
    bool Do(Change&& change) noexcept {
        return rig.world->With<DynamicMeshComponent>(component, change).IsOk();
    }

    template <class Change>
    bool EditMesh(Change&& change) noexcept {
        return EditComponent(
                   *rig.world, component,
                   [&](DynamicMeshComponent& mesh) noexcept { return mesh.EditMesh(change); })
            .IsOk();
    }

    SharedPtr<SceneMesh> Drawn() noexcept {
        SharedPtr<SceneMesh> drawn;
        CHECK(Do([&](DynamicMeshComponent& mesh) noexcept { drawn = mesh.RuntimeMesh(); }));
        return drawn;
    }

    SceneMaterialRef MaterialOf(uint32 section) noexcept {
        SceneMaterialRef material;
        CHECK(Do([&](DynamicMeshComponent& mesh) noexcept {
            material = mesh.SectionMaterial(section);
        }));
        return material;
    }

    // 한 프레임을 만들고 렌더러가 받아들인다. 바뀐 것은 changes에 남는다.
    bool Frame() noexcept {
        changes = nullptr;
        if (!rig.Frame(frame) || frame.packets.Size() != 1) {
            return false;
        }

        changes = &frame.packets[0].changes;
        return Accept(rig);
    }

    // 마지막 프레임이 메시를 새로 싣지 않았다.
    bool KeptTheMesh() const noexcept {
        return changes->meshAdds.IsEmpty();
    }

    SceneRig rig;
    ObjectHandle component;
    RenderSceneFrame frame;
    const render::SceneChangeList* changes = nullptr;
};

// 구간의 번호는 머티리얼 슬롯이 아니다. 장면은 구간마다 제 슬롯의 머티리얼을 쓴다.
TEST(DynamicMeshComponentDrawing_SectionsUseTheirSlots) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    CHECK(!bench.Drawn());
    REQUIRE(bench.Do([&](DynamicMeshComponent& mesh) noexcept {
        SoftObjectRef<MaterialBase> material(bench.rig.allocator);
        material.asset = MaterialAsset;
        CHECK(mesh.SetMaterial(5, material));
    }));
    REQUIRE(bench.EditMesh(&BuildStrip) && bench.EditMesh(&Raise));
    // 여러 번 고쳐도 장면을 맞출 때 한 번 만든다.
    CHECK(!bench.Drawn());
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    CHECK(mesh->SectionCount() == 2 && mesh->VertexCount() == 12);
    CHECK(mesh->Bounds().box.max.z == 7.0);
    CHECK(bench.MaterialOf(0).IsNull() && bench.MaterialOf(1) == SceneMaterialRef(MaterialAsset));
    CHECK(bench.MaterialOf(2).IsNull());
    REQUIRE(bench.changes->adds.Size() == 1 && bench.changes->meshAdds.Size() == 1);
    const render::RenderInstanceDesc& instance = bench.changes->adds[0].desc;
    REQUIRE(instance.sectionMaterials.Size() == 2);
    CHECK(instance.sectionMaterials[0].IsNull() && !instance.sectionMaterials[1].IsNull());
    CHECK(instance.wireframeColor == Color(0, 188, 255, 255));
}

// 값만 바꾼 편집은 정점만 보내고, 삼각형이 바뀐 편집은 그 프레임에 새 메시로 바꾼다.
TEST(DynamicMeshComponentDrawing_EditsReachTheScene) {
    DrawBench bench;
    REQUIRE(bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    const SharedPtr<SceneMesh> first = bench.Drawn();
    REQUIRE(first);
    REQUIRE(bench.EditMesh(&Raise));
    CHECK(bench.Drawn() == first && first->VertexRevision() != 0);
    REQUIRE(bench.Frame());
    CHECK(bench.KeptTheMesh() && bench.changes->adds.IsEmpty() &&
          bench.changes->boundsUpdates.Size() == 1);

    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
        return Done();
    }));
    // 새 메시가 생길 때까지 앞 모양을 그린다. 그 사이의 편집은 새 메시가 읽는다.
    const uint64 revision = first->VertexRevision();
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.SetPosition(0, Vec3d(0.0, 0.0, 9.0)) == MeshEditStatus::Ok);
        return Done();
    }));
    CHECK(bench.Drawn() == first && first->VertexRevision() == revision);
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> second = bench.Drawn();
    REQUIRE(second && second != first);
    CHECK(second->SectionCount() == 1 && second->VertexCount() == 9 &&
          second->Bounds().box.max.z == 9.0);
    CHECK(bench.changes->adds.Size() == 1 && bench.changes->removes.Size() == 1);

    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        mesh.Clear();
        return Done();
    }));
    REQUIRE(bench.Frame());
    CHECK(!bench.Drawn() && bench.changes->adds.IsEmpty() && bench.changes->removes.Size() == 1);
    REQUIRE(bench.EditMesh(&BuildStrip) && bench.Frame());
    CHECK(bench.Drawn() && bench.changes->adds.Size() == 1);
}

TEST(DynamicMeshComponentDrawing_SettingsRedraw) {
    DrawBench bench;
    REQUIRE(bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    const SharedPtr<SceneMesh> plain = bench.Drawn();
    REQUIRE(plain);
    // 정점 값만 달라지는 설정은 메시를 그대로 쓴다.
    const auto changesVertices = [&](auto&& change) noexcept {
        const uint64 revision = plain->VertexRevision();
        return bench.Do(change) && bench.Frame() && bench.KeptTheMesh() && bench.Drawn() == plain &&
               plain->VertexRevision() > revision;
    };
    CHECK(changesVertices([](DynamicMeshComponent& mesh) noexcept { mesh.SetFlatShading(true); }));
    CHECK(changesVertices([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetTangents(DynamicMeshTangentMode::None);
    }));
    CHECK(changesVertices([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetVertexColorSpace(DynamicMeshVertexColorSpace::LinearToSrgb);
    }));

    // 색을 보이면 모든 구간이 정점 색 머티리얼이다.
    CHECK(changesVertices([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetOverrideRenderMaterial(ToolMaterial);
        mesh.SetColorOverride(DynamicMeshColorMode::Constant);
    }));
    CHECK(bench.MaterialOf(0) == SceneMaterialRef(EngineVertexColorMaterialId) &&
          bench.MaterialOf(1) == SceneMaterialRef(EngineVertexColorMaterialId));
    REQUIRE(bench.changes->adds.Size() == 1);
    CHECK(bench.changes->adds[0].desc.sectionMaterials[0] ==
              bench.changes->adds[0].desc.sectionMaterials[1] &&
          !bench.changes->adds[0].desc.sectionMaterials[0].IsNull());
    CHECK(changesVertices(
        [](DynamicMeshComponent& mesh) noexcept { mesh.SetConstantColor(Color(9, 8, 7)); }));
    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetColorOverride(DynamicMeshColorMode::None);
    }));
    CHECK(bench.MaterialOf(0) == SceneMaterialRef(ToolMaterial) &&
          bench.MaterialOf(1) == SceneMaterialRef(ToolMaterial));
    REQUIRE(bench.Frame());

    // 양면은 장면의 컬링만 끈다. 메시와 정점은 그대로다.
    for (const bool twoSided : {true, false}) {
        const uint64 revision = plain->VertexRevision();
        REQUIRE(bench.Do([&](DynamicMeshComponent& mesh) noexcept { mesh.SetTwoSided(twoSided); }));
        REQUIRE(bench.Frame());
        CHECK(bench.KeptTheMesh() && bench.Drawn() == plain && plain->VertexRevision() == revision);
        REQUIRE(bench.changes->adds.Size() == 1);
        const uint32 flags = bench.changes->adds[0].desc.flags;
        CHECK(((flags & render::RenderInstanceDrawBackFaces) != 0) == twoSided);
    }

    REQUIRE(bench.Frame());
    CHECK(bench.changes->adds.IsEmpty() && bench.KeptTheMesh());
}

// 고른 삼각형을 보조 구간으로 옮기고, 그 구간만 다른 머티리얼로 그리거나 숨긴다.
TEST(DynamicMeshComponentDrawing_SecondarySections) {
    DrawBench bench;
    REQUIRE(bench.Begin() && bench.EditMesh(&BuildStrip));
    uint32 selected = 0;
    REQUIRE(bench.Do([&](DynamicMeshComponent& mesh) noexcept {
        mesh.SetSecondaryTriangles(DynamicMeshComponent::TriangleFilter::CreateLambda(
            [&selected](const DynamicMesh&, uint32 triangle) noexcept {
                return triangle == selected;
            }));
    }));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> first = bench.Drawn();
    REQUIRE(first && first->SectionCount() == 3);
    CHECK(first->IsSectionVisible(2));
    // 제 머티리얼이 없으면 다른 구간과 같은 규칙이다.
    REQUIRE(bench.Do(
        [](DynamicMeshComponent& mesh) noexcept { mesh.SetOverrideRenderMaterial(ToolMaterial); }));
    CHECK(bench.MaterialOf(2) == SceneMaterialRef(ToolMaterial));
    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetSecondaryRenderMaterial(SelectionMaterial);
    }));
    CHECK(bench.MaterialOf(0) == SceneMaterialRef(ToolMaterial) &&
          bench.MaterialOf(2) == SceneMaterialRef(SelectionMaterial));
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() == first && bench.KeptTheMesh() && bench.changes->adds.Size() == 1);

    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept { mesh.SetSecondaryVisible(false); }));
    REQUIRE(bench.Frame());
    CHECK(!first->IsSectionVisible(2) && first->IsSectionVisible(0));
    // 장면은 모든 구간의 값을 싣는다.
    REQUIRE(bench.changes->sectionStateUpdates.Size() == 1);
    const Span<const uint8> states = bench.changes->sectionStateUpdates[0].states;
    REQUIRE(states.Size() == 3);
    CHECK(states[0] == 0 && states[1] == 0 && states[2] == render::RenderSectionHidden);

    // 고른 것이 바뀌었다고 알리면 다시 나눈다. 숨긴 것은 그대로다.
    selected = 1;
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() == first);
    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept { mesh.RefreshDrawing(); }));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> second = bench.Drawn();
    REQUIRE(second && second != first && second->SectionCount() == 2);
    CHECK(second->IsSectionVisible(0) && !second->IsSectionVisible(1));

    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetSecondaryTriangles({});
        mesh.SetSecondaryVisible(true);
    }));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn() && bench.Drawn()->SectionCount() == 2);
    CHECK(bench.Drawn()->IsSectionVisible(1));
    CHECK(bench.MaterialOf(1) == SceneMaterialRef(ToolMaterial));
}

// 색을 정하는 함수를 바꾸거나 다시 부르게 하면 정점만 바뀐다.
TEST(DynamicMeshComponentDrawing_ColorFunctions) {
    DrawBench bench;
    REQUIRE(bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    render::RenderVertexStreamDesc streams[SceneMesh::MaxStreams];
    const auto firstColor = [&]() noexcept {
        const render::RenderMeshDesc desc =
            mesh->MakeRenderDesc(render::RenderBufferRef{SlotHandle{1, 1}}, streams);
        Color color;
        platform::MemoryCopy(&color, mesh->BufferBytes().Data() + desc.streams.Last().offset,
                             sizeof(color));
        return color;
    };
    CHECK(firstColor() == Color(255, 255, 255, 255));
    Color chosen(10, 20, 30);
    REQUIRE(bench.Do([&](DynamicMeshComponent& component) noexcept {
        component.SetTriangleColors(DynamicMeshComponent::TriangleColor::CreateLambda(
            [&chosen](const DynamicMesh&, uint32) noexcept { return chosen; }));
    }));
    CHECK(firstColor() == Color(10, 20, 30));
    chosen = Color(40, 50, 60);
    CHECK(firstColor() == Color(10, 20, 30));
    REQUIRE(bench.Do([](DynamicMeshComponent& component) noexcept { component.RefreshDrawing(); }));
    CHECK(firstColor() == Color(40, 50, 60));

    // 함수를 끄면 정점 색으로 돌아가고, 바꾸는 함수는 그 색을 받는다.
    REQUIRE(bench.EditMesh([](DynamicMesh& edited) noexcept {
        CHECK(edited.Attributes().EnableColors());
        CHECK(edited.Attributes().Colors()->CreatePerVertex());
        for (const uint32 element : edited.Attributes().Colors()->Elements()) {
            CHECK(edited.Attributes().Colors()->SetValue(element, Vec4(1.0f, 0.0f, 0.0f, 1.0f)) ==
                  MeshEditStatus::Ok);
        }

        return Done();
    }));
    REQUIRE(bench.Do([](DynamicMeshComponent& component) noexcept {
        component.SetTriangleColors({});
        component.SetVertexColorRemap(DynamicMeshComponent::VertexColorRemap::CreateLambda(
            [](const LinearColor& color) noexcept {
                return LinearColor(color.g, color.r, color.b, color.a);
            }));
    }));
    CHECK(firstColor() == Color(0, 255, 0, 255));
    CHECK(bench.Drawn() == mesh);
}

// 그리는 함수가 도는 동안에는 메시도 그 함수들도 바꾸지 못한다.
TEST(DynamicMeshComponentDrawing_FunctionsCannotChangeTheMesh) {
    ErrorLogs logs;
    DrawBench bench;
    REQUIRE(logs.ready && bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    const uint32 before = logs.Count();
    uint32 asked = 0;
    REQUIRE(bench.Do([&](DynamicMeshComponent& mesh) noexcept {
        DynamicMeshComponent* const self = &mesh;
        mesh.SetTriangleColors(DynamicMeshComponent::TriangleColor::CreateLambda(
            [&asked, self](const DynamicMesh&, uint32) noexcept {
                if (asked++ == 0) {
                    CHECK(self->EditMesh(&BuildStrip).Error() == ErrorCode::Busy);
                    self->SetTriangleColors({});
                    self->SetSecondaryTriangles({});
                    self->SetVertexColorRemap({});
                    self->RefreshDrawing();
                }

                return Color(1, 2, 3);
            }));
    }));
    CHECK(asked == 4 && logs.Count() == before + 4);
    // 끝난 뒤에는 바꿀 수 있다.
    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept { mesh.SetTriangleColors({}); }));
    CHECK(asked == 4 && logs.Count() == before + 4);
    REQUIRE(bench.EditMesh(&Raise));
}

// 숨은 동안에는 메시를 놓고, 보이면 지금 값으로 만든다.
TEST(DynamicMeshComponentDrawing_HiddenComponentsHoldNoMesh) {
    DrawBench bench;
    REQUIRE(bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    REQUIRE(bench.Drawn());
    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept { mesh.SetVisibility(false); }));
    REQUIRE(bench.Frame());
    CHECK(!bench.Drawn() && bench.changes->removes.Size() == 1);
    REQUIRE(bench.EditMesh(&Raise));
    REQUIRE(bench.Do([](DynamicMeshComponent& mesh) noexcept { mesh.SetVisibility(true); }));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn());
    CHECK(bench.Drawn()->Bounds().box.max.z == 7.0 && bench.changes->adds.Size() == 1);
}

// float에 담을 수 없는 위치가 있으면 그리지 않고 한 번 알린다. 고치면 다시 그린다.
TEST(DynamicMeshComponentDrawing_UndrawablePositionsAreReportedOnce) {
    ErrorLogs logs;
    DrawBench bench;
    REQUIRE(logs.ready && bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    const uint32 before = logs.Count();
    for (const double height : {1.0e39, 2.0e39}) {
        REQUIRE(bench.EditMesh([&](DynamicMesh& mesh) noexcept {
            CHECK(mesh.SetPosition(0, Vec3d(0.0, 0.0, height)) == MeshEditStatus::Ok);
            return Done();
        }));
        REQUIRE(bench.Frame());
        CHECK(!bench.Drawn() && logs.Count() == before + 1);
    }

    REQUIRE(bench.EditMesh(&Raise) && bench.Frame());
    REQUIRE(bench.Drawn());
    CHECK(bench.Drawn()->Bounds().box.max.z == 7.0 && logs.Count() == before + 1);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(DynamicMeshComponentDrawing_UndoRedraws) {
    DrawBench bench;
    REQUIRE(bench.Begin() && bench.EditMesh(&BuildStrip) && bench.Frame());
    World& world = *bench.rig.world;
    const Guid fields[] = {FieldOf(bench.rig.types, "mesh")};
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, fields[0], before));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(3) == MeshEditStatus::Ok);
        return Raise(mesh);
    }));
    REQUIRE(bench.Frame() && bench.Drawn());
    CHECK(bench.Drawn()->VertexCount() == 9);

    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    REQUIRE(bench.Frame() && bench.Drawn());
    CHECK(bench.Drawn()->VertexCount() == 12 && bench.Drawn()->Bounds().box.max.z == 0.0);
}
#endif

// 코드의 고정 id가 필수 콘텐츠 표와 같다. 어긋나면 쿠킹한 게임에서 색 재정의가 기본 머티리얼로
// 보인다.
TEST(DynamicMeshComponentDrawing_VertexColorMaterialIsAlwaysCooked) {
    CHECK(engine_content_test::IsRequiredEngineAsset("/Engine/Materials/M_VertexColor",
                                                     EngineVertexColorMaterialId));
}

} // namespace dynamic_mesh_component_drawing_tests_file
