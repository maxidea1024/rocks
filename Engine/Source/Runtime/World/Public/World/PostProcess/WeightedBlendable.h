#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 볼륨·카메라가 거는 후처리 머티리얼 하나다(UE FWeightedBlendable — Docs/Design/Renderer
// 51.9.7절). material은 PostProcess 영역의 Material이나 MaterialInstance다. 같은 기반 머티리얼의
// 인스턴스가 여럿 걸리면 매개변수 값을 가중치로 섞어 한 번만 그린다.
//
// 사용 예:
//   WeightedBlendable blendable(allocator);
//   blendable.weight = 0.5f;
//   blendable.material.asset = rainOnLens;
//   (void)assets.weightedBlendables.TryPushBack(Move(blendable));
ROCKS_STRUCT()
struct WeightedBlendable {
    ROCKS_GENERATED_BODY()

    explicit WeightedBlendable(Allocator& allocator) noexcept : material(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Weighted Blendable", Min = 0, Max = 1,
                   Help = "0 turns the material off. 1 applies it fully.")
    float weight = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Weighted Blendable",
                   Help = "Material or material instance in the Post Process domain.")
    SoftObjectRef<Object> material;

    friend bool operator==(const WeightedBlendable&, const WeightedBlendable&) noexcept = default;
};

} // namespace rocks
