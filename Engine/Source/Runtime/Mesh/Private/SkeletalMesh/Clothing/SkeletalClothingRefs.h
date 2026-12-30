#pragma once

#include <Core/Containers/Span.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Object/StructRefArray.h>

namespace rocks {

// 천 검증이 보는 천 목록이다(객체의 StructRefArray 또는 쿠킹 천 값 포인터 — 쿠킹 처리기가
// 쿠킹 LOD 번호로 옮긴 lodMap으로 검증한다, Docs/Design/ClothSimulation 8.9절 5). Mesh 모듈
// 안(렌더 검증·천 검증)에서만 쓴다. 목록은 이 값보다 오래 살아야 한다.
class SkeletalClothingRefs {
public:
    explicit SkeletalClothingRefs(const StructRefArray<ClothingData>& values) noexcept
        : values_(&values) {
    }

    explicit SkeletalClothingRefs(Span<const ClothingData* const> pointers) noexcept
        : pointers_(pointers) {
    }

    usize Size() const noexcept {
        return values_ != nullptr ? values_->Size() : pointers_.Size();
    }

    const ClothingData& operator[](usize index) const noexcept {
        return values_ != nullptr ? (*values_)[index] : *pointers_[index];
    }

private:
    const StructRefArray<ClothingData>* values_ = nullptr;
    Span<const ClothingData* const> pointers_;
};

} // namespace rocks
