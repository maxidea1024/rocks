#pragma once

#include "MeshLodTestSupport.h"

#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 간접 조명이 표면을 읽을 때 그릴 LOD를 따로 보내는 시험들이 함께 쓰는 장면이다(Docs/Design/
// EngineRuntime 30.9.7절 ML5d). 시험 메시의 문턱은 1·0.5·0.25이고 기본 목표는 0.15이므로 LOD 2를
// 보낸다.
namespace rocks::test::indirect_mesh_test_support {

using namespace rocks::test::mesh_lod_test_support;

inline constexpr AssetId IndirectSecondMaterial{Guid{0x5253494d00000000ull, 1}};
inline constexpr uint32 IndirectLod = 2;
// 읽는 view가 없어진 뒤 쥐고 있는 Prepare 수다.
inline constexpr int32 IndirectKeepFrames = 120;

// Radia를 쓰는 view가 있고 정적 메시 하나를 그리는 장면이다.
struct IndirectRig : LodRig {
    IndirectRig() noexcept {
        gi = render::DynamicGiMethod::Radia;
    }

    // 메시를 놓고 LOD 0을 그린다. 장면은 앞 프레임의 view를 보므로 간접 메시는 다음 프레임에 온다.
    template <class T = StaticMeshComponent>
    bool Open() noexcept {
        Look(StaticDistances[0]);
        ObjectHandle actor;
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        component = AddMeshTo<T>(*world, actor, MaterialAsset);
        return !component.IsNull() && ApplyMesh(MeshInfo());
    }

    // Open과 같고 스플라인 메시를 놓는다. Static(기본값)은 게임이 시작된 뒤 메시를 바꾸지 못한다.
    bool OpenSpline() noexcept {
        Look(StaticDistances[0]);
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        auto spawned = world->SpawnActor<SceneActor>();
        if (!spawned) {
            return false;
        }

        auto added = world->AddComponent<SplineMeshComponent>(spawned.Value());
        if (!added) {
            return false;
        }

        component = added.Value();
        return Static([](StaticMeshComponent& spline) noexcept {
                   spline.SetMobility(ComponentMobility::Movable);
                   return true;
               }) &&
               SetTestMesh(*world, allocator, component, MaterialAsset) && ApplyMesh(MeshInfo());
    }

    bool Draw() noexcept {
        RenderSceneFrame frame;
        if (!ViewFrame(frame) || Changes(frame).adds.Size() != 1 ||
            !Changes(frame).indirectMeshes.IsEmpty()) {
            return false;
        }

        instance = Changes(frame).adds[0].id;
        connection->Commit(true);
        return true;
    }

    bool Show() noexcept {
        return Open() && Draw() && Sends() && resources.lastMeshKey.lod == IndirectLod;
    }

    // 섹션이 둘인 LOD 2와 머티리얼 슬롯 둘을 가진 메시다.
    bool OpenWithTwoSections(MaterialRenderState second) noexcept {
        resources.twoSectionLod = IndirectLod;
        resources.Ensure(IndirectSecondMaterial).state = second;
        StaticMeshLoadInfo info = MeshInfo();
        info.materialSlotCount = 2;
        return Open() && info.renderSlotMaterials.TryPushBack(IndirectSecondMaterial).IsOk() &&
               ApplyMesh(info) && Draw();
    }

    // frame이 이 인스턴스의 간접 메시 하나를 싣는가다. 실은 것을 적어 둔다.
    bool Takes(const RenderSceneFrame& frame) noexcept {
        const Span<const render::RenderInstanceIndirectMesh> updates =
            Changes(frame).indirectMeshes;
        if (updates.Size() != 1 || updates[0].id != instance || updates[0].mesh.IsNull()) {
            return false;
        }

        mesh = updates[0].mesh;
        material = updates[0].sectionMaterials.IsEmpty() ? render::RenderMaterialId{}
                                                         : updates[0].sectionMaterials[0];
        return !material.IsNull();
    }

    // 다음 프레임이 인스턴스는 그대로 두고 간접 메시만 보내는가다.
    bool Sends() noexcept {
        RenderSceneFrame frame;
        const bool sent = ViewFrame(frame) && KeepsInstances(frame) && Takes(frame);
        connection->Commit(true);
        return sent && Settles(2);
    }

    // 다음 프레임이 보낸 것을 지우는가다.
    bool Clears() noexcept {
        RenderSceneFrame frame;
        const bool cleared = ViewFrame(frame) && KeepsInstances(frame) &&
                             Changes(frame).indirectMeshes.Size() == 1 &&
                             Changes(frame).indirectMeshes[0].id == instance &&
                             Changes(frame).indirectMeshes[0].mesh.IsNull();
        connection->Commit(true);
        return cleared && Settles(2);
    }

    // 인스턴스도 간접 메시도 보내지 않는 프레임이 count번 이어지는가다.
    bool Settles(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            RenderSceneFrame frame;
            const bool kept = ViewFrame(frame) && KeepsInstances(frame) &&
                              Changes(frame).indirectMeshes.IsEmpty();
            connection->Commit(true);
            if (!kept) {
                return false;
            }
        }

        return true;
    }

    render::RenderInstanceId instance;
    render::RenderMeshId mesh;
    render::RenderMaterialId material;
};

} // namespace rocks::test::indirect_mesh_test_support
