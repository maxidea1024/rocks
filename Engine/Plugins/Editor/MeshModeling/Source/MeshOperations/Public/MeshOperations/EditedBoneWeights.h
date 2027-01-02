#pragma once

#include <Core/Containers/Span.h>
#include <DynamicMesh/MeshBoneWeights.h>
#include <MeshOperations/EditedBoneWeight.h>

namespace rocks {

// 붓이 고치는 동안의 정점 하나의 가중치다(Docs/Design/MeshModeling 6.4절 — UE
// FSkinToolWeights의 VertexWeights). 메시의 값은 16비트라 약한 변화를 쌓으면 사라지므로 실수로
// 든다. 합은 늘 1이다. 가중치가 0이 된 본도 자리가 남으면 남겨, 다음에 나머지를 줄 본으로 쓴다.
//
// 사용 예(본 3을 0.2만큼 더 따르게 한다. 나눌 본이 없으면 부모에 준다):
//   EditedBoneWeights weights = EditedBoneWeights::From(layer->Get(vertex));
//   weights.SetWeight(3, weights.WeightOf(3) + 0.2f, BoneForRemainder(3));
//   (void)layer->Set(vertex, weights.ToMesh());
class ROCKS_MESHOPERATIONS_API EditedBoneWeights {
public:
    static constexpr uint32 MaxCount = MeshBoneWeights::MaxCount;
    // 나머지 본들의 합이 이 값 이하면 나눠 가질 본이 없는 것으로 본다(UE MinimumWeightThreshold).
    static constexpr float SmallestTotal = 1.0e-4f;

    // 빈 값은 루트(본 0)를 1만큼 따르는 것이다. 그리기와 빌드도 그렇게 본다.
    static EditedBoneWeights From(const MeshBoneWeights& weights) noexcept;
    // items를 합이 1인 값으로 만든다. 같은 본이 두 번 나오지 않아야 한다. MaxCount보다 많으면 작은
    // 것부터 버린다. 모두 0이면 루트다.
    static EditedBoneWeights FromItems(Span<const EditedBoneWeight> items) noexcept;

    // 메시에 넣는 값이다. 0인 본은 빠진다.
    MeshBoneWeights ToMesh() const noexcept;

    Span<const EditedBoneWeight> Items() const noexcept {
        return Span<const EditedBoneWeight>(items_, count_);
    }

    // 따르지 않는 본은 0이다.
    float WeightOf(uint32 bone) const noexcept;

    // bone의 가중치를 value(0–1로 자른다)로 하고 나머지 본들이 저희의 비율대로 1 − value를 나눠
    // 갖게 한다. 나머지 본들의 가중치가 모두 0이면 고르게 나누고, 나머지 본이 없으면 remainder에
    // 준다. remainder가 bone이면 bone이 1이 된다. 자리가 모자라면 0인 본, 그다음 가장 작은 본을
    // 버린다.
    void SetWeight(uint32 bone, float value, uint32 remainder) noexcept;

    friend bool operator==(const EditedBoneWeights& left, const EditedBoneWeights& right) noexcept;

private:
    // bone의 자리다. 없으면 0으로 만든다. kept의 본은 버리지 않는다.
    uint32 SlotOf(uint32 bone, uint32 kept) noexcept;

    EditedBoneWeight items_[MaxCount] = {};
    uint32 count_ = 0;
};

} // namespace rocks
