#pragma once

#include <Core/Containers/Span.h>
#include <DynamicMesh/MeshBoneWeight.h>

namespace rocks {

// 정점 하나가 따르는 본들이다(UE FBoneWeights — Docs/Design/DynamicMesh 5.5.3절). 가중치가 큰 본이
// 앞이고, 같으면 번호가 작은 본이 앞이다. 가중치의 합은 언제나 Total이다. 따르는 본이 없으면 비어
// 있다. 그래서 뜻이 같은 두 값은 언제나 ==다.
//
// 사용 예:
//   const MeshBoneWeight items[] = {{hips, 1}, {spine, 3}};       // 비율만 맞으면 된다
//   const MeshBoneWeights weights = MeshBoneWeights::From(items); // spine 3/4, hips 1/4
class ROCKS_DYNAMICMESH_API MeshBoneWeights {
public:
    static constexpr uint32 MaxCount = 12;
    static constexpr uint32 Total = 65535;

    // items의 비율로 만든다. 같은 본은 더한다. 본이 MaxCount보다 많으면 가중치가 작은 것을 버린다.
    // 가중치가 모두 0이면 비어 있다.
    static MeshBoneWeights From(Span<const MeshBoneWeight> items) noexcept;

    // sets를 factors의 비율로 섞는다. 둘의 길이는 같다. 0 이하인 비율과 빈 값은 섞지 않는다. 남는
    // 것이 하나면 그 값 그대로다.
    static MeshBoneWeights Blend(Span<const MeshBoneWeights> sets,
                                 Span<const double> factors) noexcept;

    uint32 Count() const noexcept;

    bool IsEmpty() const noexcept {
        return items_[0].weight == 0;
    }

    // 본마다의 가중치다. 이 값이 바뀌거나 없어질 때까지 유효하다.
    Span<const MeshBoneWeight> Items() const noexcept {
        return Span<const MeshBoneWeight>(items_, Count());
    }

    // bone의 가중치다. 따르지 않으면 0이다.
    uint32 WeightOf(uint32 bone) const noexcept;

    friend constexpr bool operator==(const MeshBoneWeights&,
                                     const MeshBoneWeights&) noexcept = default;

private:
    // 쓰지 않는 칸은 모두 0이다.
    MeshBoneWeight items_[MaxCount] = {};
};

} // namespace rocks
