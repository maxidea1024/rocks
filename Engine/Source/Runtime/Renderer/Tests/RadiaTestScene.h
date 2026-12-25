#pragma once

#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshCards.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RadiaMeshCardTable.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

// Radia 시험들이 함께 쓰는 메시 카드와 장면이다(Docs/Design/Renderer 37.5f절 5).
//
// 사용 예:
//   renderer_test::RadiaBench bench;
//   REQUIRE(bench.ready && bench.Add(renderer_test::InstanceAddOf(0, localToWorld)));
//   const uint32 meshCards = bench.radia.MeshCardsOf(0);
namespace rocks::renderer_test {

inline constexpr render::RenderSceneId RadiaTestSceneId{12, 1, 0};

// 정육면체의 면마다 카드 하나를 둔다. 카드 두께는 반 크기의 5분의 1이다.
struct BoxCards {
    explicit BoxCards(float extent) noexcept {
        for (uint32 direction = 0; direction < render::RenderMeshCardDirections; ++direction) {
            const float side = (direction & 1u) != 0 ? 0.9f * extent : -0.9f * extent;
            render::RenderMeshCard& card = cards[direction];
            card.center = direction / 2 == 0   ? Vec3(side, 0.0f, 0.0f)
                          : direction / 2 == 1 ? Vec3(0.0f, side, 0.0f)
                                               : Vec3(0.0f, 0.0f, side);
            card.halfExtent = Vec3(extent, extent, 0.1f * extent);
            card.direction = direction;
        }

        desc.boundsMin = Vec3(-extent, -extent, -extent);
        desc.boundsMax = Vec3(extent, extent, extent);
        desc.cards = cards;
    }

    BoxCards(const BoxCards&) = delete;
    BoxCards& operator=(const BoxCards&) = delete;

    render::RenderMeshCard cards[render::RenderMeshCardDirections];
    render::RenderMeshCardsDesc desc;
};

// 반 크기 50 cm 정육면체 메시 0(카드 있음)과 1(카드 없음)이 있는 장면이다. view 하나가 원점에 있다.
struct RadiaBench {
    RadiaBench() noexcept
        : mesh(50.0), cards(50.0f), meshes(allocator), materials(allocator),
          scene(allocator, RadiaTestSceneId), table(allocator), radia(allocator) {
        view.maxDistance = 20000.0;
        // 오래된 페이지를 다시 찍는 일은 따로 시험한다.
        settings.refreshFraction = 0.0f;
        ready = materials.ready && meshes.Add(BoxMeshId(), mesh.desc).IsOk() &&
                meshes.Add(BoxMeshId(1), mesh.desc).IsOk() && table.Track(0, cards.desc).IsOk();
    }

    ~RadiaBench() {
        scene.Clear(meshes, materials);
    }

    bool ApplyScene(const render::SceneChangeList& changes = {}) noexcept {
        ++frame;
        const bool applied = scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk();
        scene.RebuildRowsUsing(materials.table.Changed(), materials, frame);
        materials.table.ClearChanged();
        return applied;
    }

    render::RadiaSceneInput Input() const noexcept {
        render::RadiaSceneInput input;
        input.views = hasView ? Span<const render::RadiaSceneView>(&view, 1)
                              : Span<const render::RadiaSceneView>();
        input.settings = settings;
        input.resolution = resolution;
        input.frame = frame;
        return input;
    }

    bool Apply(const render::SceneChangeList& changes = {}) noexcept {
        return ApplyScene(changes) && radia.Update(scene, table, Input()).IsOk();
    }

    bool Add(Span<const render::RenderInstanceAdd> adds) noexcept {
        render::SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool Add(const render::RenderInstanceAdd& add) noexcept {
        return Add(Span<const render::RenderInstanceAdd>(&add, 1));
    }

    bool Move(uint32 index, const Mat4d& localToWorld) noexcept {
        render::RenderInstanceTransform transform;
        transform.id = InstanceId(index);
        transform.localToWorld = localToWorld;
        transform.actorWorldPosition = localToWorld.GetTranslation();
        render::SceneChangeList changes;
        changes.transforms = Span<const render::RenderInstanceTransform>(&transform, 1);
        return Apply(changes);
    }

    bool SetFlags(uint32 index, uint32 flags) noexcept {
        const render::RenderInstanceFlagsUpdate update{InstanceId(index), flags};
        render::SceneChangeList changes;
        changes.flagUpdates = Span<const render::RenderInstanceFlagsUpdate>(&update, 1);
        return Apply(changes);
    }

    // 요청한 단계가 모두 받아들여질 때까지 진행한다.
    bool Settle() noexcept {
        for (uint32 step = 0; step < 64; ++step) {
            if (!Apply()) {
                return false;
            }

            if (radia.SurfaceCache().Captures().IsEmpty()) {
                return true;
            }
        }

        return false;
    }

    // 행의 direction쪽 카드의 단계다(카드가 없으면 0).
    uint32 LevelOf(uint32 row, uint32 direction) const noexcept {
        const uint32 index = radia.MeshCardsOf(row);
        if (index == render::NoRadiaMeshCards) {
            return 0;
        }

        const render::RadiaMeshCards& owner = radia.MeshCards(index);
        for (uint32 card = owner.firstCard; card < owner.firstCard + owner.cardCount; ++card) {
            if (radia.Card(card).direction == direction) {
                return radia.SurfaceCache().BaseLevel(card);
            }
        }

        return 0;
    }

    SystemAllocator allocator;
    BoxMesh mesh;
    BoxCards cards;
    render::RenderMeshTable meshes;
    ReadyMaterials materials;
    render::RenderScene scene;
    render::RadiaMeshCardTable table;
    render::RadiaScene radia;
    render::RadiaSceneView view;
    render::RadiaSettings settings;
    float resolution = 1.0f;
    uint64 frame = 0;
    bool hasView = true;
    bool ready = false;
};

} // namespace rocks::renderer_test
