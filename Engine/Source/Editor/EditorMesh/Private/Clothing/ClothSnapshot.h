#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>

namespace rocks::editor {

// 스킨 메시의 천에서 Clothing 탭이 보이는 값만 옮긴 사본이다(Docs/Design/MeshEditor 12.5절 MX4c).
// 시뮬레이션 메시와 마스크 값은 옮기지 않는다. 값 타입이다(동기화 없음).
struct ClothSnapshot {
    // 칠한 마스크 하나다.
    struct Mask {
        Name name;
        ClothWeightTarget target = ClothWeightTarget::None;
        bool enabled = false;
    };

    // 천 LOD의 렌더 매핑 설정이다(UE "Mesh Proxy Deformer" 칸 셋).
    struct Deformer {
        bool useMultipleInfluences = false;
        float skinningKernelRadius = 0.0f;
        bool smoothTransition = false;

        bool operator==(const Deformer&) const noexcept = default;
    };

    struct Lod {
        explicit Lod(Allocator& allocator) noexcept : masks(allocator) {
        }

        Array<Mask> masks;
        Deformer deformer;
        // 시뮬레이션 정점 색이 있는지다(마스크로 옮길 수 있음).
        bool hasColors = false;
    };

    struct Cloth {
        explicit Cloth(Allocator& allocator) noexcept : lods(allocator) {
        }

        Name name;
        Array<Lod> lods;
    };

    explicit ClothSnapshot(Allocator& allocator) noexcept : cloths(allocator) {
    }

    Array<Cloth> cloths;
};

} // namespace rocks::editor
