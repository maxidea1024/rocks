#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <WorldIntegration/Meshes/MeshLodSelection.h>

namespace rocks {

// 화면 크기로 LOD를 고르는 정적 메시 하나다.
struct MeshLodTableEntry {
    // 월드 경계 구다(cm).
    Vec3d center;
    double radius = 0.0;
    float screenSizes[StaticMeshMaxLods] = {};
    uint32 lodCount = 0;
    int32 minLod = 0;
    // 지금 LOD다.
    int32 lod = 0;
};

// 렌더 장면이 정적 메시의 LOD를 고르는 표다(Docs/Design/EngineRuntime 30.9.3절 ML2). 정적 메시는
// 수가 많으므로 컴포넌트를 찾지 않고 이 표만 돈다. 프리미티브 번호마다 항목이 하나까지 있다.
//
// 사용 예:
//   if (auto stored = table.Set(primitive, entry); !stored) { ... }
//   table.Select(views, distanceScale, [&](uint32 primitive, int32 lod) noexcept { ... });
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API MeshLodTable {
public:
    explicit MeshLodTable(Allocator& allocator) noexcept;

    // primitive의 항목을 넣거나 바꾼다. 오류: 할당 실패(항목이 없는 채로 남는다).
    Result<void> Set(uint32 primitive, const MeshLodTableEntry& entry) noexcept;
    // 항목이 없으면 아무 일도 하지 않는다.
    void Remove(uint32 primitive) noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

    // 항목마다 LOD를 고르고, 앞과 달라진 것만 changed(primitive, lod)로 알린다. view가 없으면 아무
    // 것도 바꾸지 않는다. changed 안에서 표를 고치지 않는다.
    template <typename Changed>
    void Select(Span<const MeshLodView> views, float distanceScale, Changed&& changed) noexcept {
        if (views.IsEmpty()) {
            return;
        }

        for (usize index = 0; index < entries_.Size(); ++index) {
            MeshLodTableEntry& entry = entries_[index];
            const int32 lod = SelectStaticMeshLod(
                views, entry.center, entry.radius,
                Span<const float>(entry.screenSizes, entry.lodCount), entry.minLod, distanceScale);
            if (lod != entry.lod) {
                entry.lod = lod;
                changed(primitives_[index], lod);
            }
        }
    }

private:
    static constexpr uint32 NoEntry = NumericLimits<uint32>::Max();

    Array<MeshLodTableEntry> entries_;
    // 항목 순서의 프리미티브 번호다.
    Array<uint32> primitives_;
    // 프리미티브 번호마다의 항목 자리다.
    Array<uint32> slots_;
};

} // namespace rocks
