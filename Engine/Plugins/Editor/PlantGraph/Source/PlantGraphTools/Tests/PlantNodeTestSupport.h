// 노드의 설정과 메시를 주는 시험의 도우미다(Docs/Design/Foliage 16.11절).
#pragma once

#include "PlantGraphToolsTestEnv.h"
#include "PlantSkeletonTestSupport.h"

#include <Base/InitializerList.h>
#include <ObjectSerialization/StructRecord.h>

namespace rocks::test::plant_graph_tools {

// 노드의 설정을 적는다. 정하지 않은 것은 기본값이다.
template <class Settings, class Fill>
void SetPlantSettings(PlantTestDocument& document, Guid node, Fill&& fill) noexcept {
    ObjectRegistry& objects = document.env.objects;
    const auto save = [&](Settings& settings) noexcept {
        fill(settings);
        auto lease =
            objects.Types().AcquireValueType(GeneratedType<Settings>::Id(), TypeKind::Struct);
        REQUIRE(lease);
        document.SetRecord(node, SaveStructRecord(document.env.allocator, objects,
                                                  objects.OwnerAccess(), lease.Value(), &settings));
    };
    if constexpr (requires(Settings& to, const Settings& from) { to.TryCopyFrom(from); }) {
        Settings settings(objects.ObjectAllocator());
        save(settings);
    } else {
        Settings settings;
        save(settings);
    }
}

// 번호마다 네모 한 장을 주는 메시 소스다. 번호가 곧 변의 길이(cm)다.
class SquareMeshes final : public plant::PlantMeshSource {
public:
    Result<SharedPtr<const plant::PlantSourceMesh>>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override {
        using Out = Result<SharedPtr<const plant::PlantSourceMesh>>;
        ++finds;
        if (failure != ErrorCode::None) {
            return Out::Failure(failure);
        }

        const float half = (static_cast<float>(mesh.asset.value.low) + extraSide) * 0.5f;
        constexpr uint32 Corners[] = {0, 1, 2, 0, 2, 3};
        Array<Vec3> positions(allocator);
        Array<uint32> indices(allocator);
        for (const Vec3& corner : {Vec3(-half, -half, 0.0f), Vec3(half, -half, 0.0f),
                                   Vec3(half, half, 0.0f), Vec3(-half, half, 0.0f)}) {
            CHECK(positions.TryPushBack(corner));
        }

        CHECK(indices.TryReserve(squares * 6));
        for (usize square = 0; square < squares; ++square) {
            CHECK(indices.TryAppend(Span<const uint32>(Corners)));
        }

        auto made = SharedPtr<plant::PlantSourceMesh>::TryMake(allocator, allocator);
        CHECK(made && made.Value()->Fill(Move(positions), Move(indices)));
        return Out::Success(SharedPtr<const plant::PlantSourceMesh>(Move(made.Value())));
    }

    Allocator& allocator = plant_skeleton::TestAllocator();
    ErrorCode failure = ErrorCode::None;
    float extraSide = 0.0f;
    usize squares = 1;
    uint32 finds = 0;
};

inline AssetId SquareOf(uint64 side) noexcept {
    return AssetId{Guid{0x53515541524553ull, side}};
}

} // namespace rocks::test::plant_graph_tools
