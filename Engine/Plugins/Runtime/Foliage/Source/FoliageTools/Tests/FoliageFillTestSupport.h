#pragma once

// 액터를 채우는 시험의 공용 틀이다(Docs/Design/Foliage 9.8절): 충돌이 없는 400 cm 바닥 메시 둘과
// 그것을 단 Actor.
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageStrokeTestSupport.h"

#include "../../../../../../Source/Runtime/Mesh/Tests/StaticMeshLodTestSupport.h"
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::test::foliage_fill {

using namespace rocks::test::foliage_stroke;
using namespace static_mesh_lod_test_support;

inline constexpr uint64 PaintedFloor = 0x7f11;
inline constexpr uint64 PlainFloor = 0x7f12;
inline constexpr float FloorHalf = 200.0f;
inline constexpr int32 FloorSquares = 20;
inline constexpr float SquareSide = FloorHalf * 2.0f / static_cast<float>(FloorSquares);
// 삼각형 하나의 기댓값이 1.4라, 조각마다 반올림하면 800개로 줄어든다.
inline constexpr float FloorDensity = 7000.0f;
inline constexpr double FloorCount = 1120.0;
inline constexpr double FloorTolerance = 70.0;

inline void FillDense(FoliageTypeStaticMesh& type) noexcept {
    type.density = FloorDensity;
}

inline bool IsFull(usize count) noexcept {
    return math::Abs(static_cast<double>(count) - FloorCount) < FloorTolerance;
}

// z = 0의 400 cm 정사각형을 잘게 나눈 바닥이다. 충돌이 없다. colored면 x가 0 이상인 정점이 빨갛다.
inline bool FillFloor(StaticMesh& mesh, MemoryBulkSource& bulk, bool colored) noexcept {
    Array<LodVertex> vertices(FoliageAllocator());
    Array<uint32> triangles(FoliageAllocator());
    constexpr uint32 Row = static_cast<uint32>(FloorSquares) + 1;
    for (int32 y = 0; y <= FloorSquares; ++y) {
        for (int32 x = 0; x <= FloorSquares; ++x) {
            LodVertex vertex;
            vertex.position = Vec3(static_cast<float>(x) * SquareSide - FloorHalf,
                                   static_cast<float>(y) * SquareSide - FloorHalf, 0.0f);
            vertex.color = Color(x * 2 >= FloorSquares ? 255 : 0, 0, 0, 255);
            if (!vertices.TryPushBack(vertex)) {
                return false;
            }

            if (x == FloorSquares || y == FloorSquares) {
                continue;
            }

            const uint32 first = static_cast<uint32>(y) * Row + static_cast<uint32>(x);
            const uint32 corners[] = {first, first + Row + 1, first + 1,
                                      first, first + Row,     first + Row + 1};
            if (!triangles.TryAppend(Span<const uint32>(corners))) {
                return false;
            }
        }
    }

    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(FoliageAllocator());
    LodLayout layout;
    layout.colors = colored;
    if (!lod || !WriteLod(*lod.Value(), bytes, vertices.View(), triangles.View(), layout)) {
        return false;
    }

    MeshRenderSection section;
    section.triangleCount = static_cast<uint32>(triangles.Size() / 3);
    section.maxVertex = static_cast<uint32>(vertices.Size() - 1);
    auto stored = bulk.Add(Move(bytes));
    if (!stored || !lod.Value()->sections.TryPushBack(section)) {
        return false;
    }

    lod.Value()->data = stored.Value();
    mesh.renderData.box =
        Box<double>(Vec3d(-FloorHalf, -FloorHalf, -1.0), Vec3d(FloorHalf, FloorHalf, 1.0));
    mesh.renderData.sphereRadius = 300.0;
    return true;
}

inline bool AddFloors(PlantAssets& plants, Span<MemoryBulkSource> bulks) noexcept {
    ObjectRegistry& registry = *plants.env.source;
    for (const uint64 id : {PaintedFloor, PlainFloor}) {
        const bool colored = id == PaintedFloor;
        MemoryBulkSource& bulk = bulks[colored ? 0 : 1];
        const ObjectHandle made = plants.AddMesh(
            id,
            [&](StaticMesh& mesh, ObjectHandle handle) noexcept {
                return registry.AddElement(registry.OwnerAccess(), handle, mesh.materialSlots) &&
                       FillFloor(mesh, bulk, colored);
            },
            &bulk);
        if (made.IsNull()) {
            return false;
        }
    }

    return true;
}

struct FillBench : StrokeBench {
    explicit FillBench(SurfaceBench::EditGrass edit = &FillDense) noexcept
        : StrokeBench(edit, &AddFloors) {
    }

    // 바닥 하나를 단 새 Actor다.
    template <class T>
    ObjectHandle AddFloor(uint64 mesh, const Transform& place = {}) noexcept {
        const ObjectHandle actor = surface.AddActor();
        auto added = Current().AddComponent<T>(actor);
        SoftObjectRef<StaticMesh> value(surface.allocator);
        CHECK(added && value.TryAssign(asset_test::FixedId(mesh), StringView()) &&
              Current().With<T>(added.Value(), [&](T& component) noexcept -> Result<void> {
                  auto set = component.SetStaticMesh(value);
                  return set ? component.SetRelativeTransform(place) : Move(set);
              }));
        floor = added ? added.Value() : ObjectHandle{};
        return actor;
    }

    // 새 획으로 채우고 끝낸다.
    usize FillOnce(const FoliagePaintType& paint, ObjectHandle actor) noexcept {
        FoliageStroke stroke = Begin();
        auto filled = stroke.Fill(paint, actor);
        CHECK(filled && stroke.Finish());
        return filled ? filled.Value().added : 0;
    }

    // 마지막에 더한 바닥의 컴포넌트다.
    ObjectHandle floor;
};

} // namespace rocks::test::foliage_fill
#endif
