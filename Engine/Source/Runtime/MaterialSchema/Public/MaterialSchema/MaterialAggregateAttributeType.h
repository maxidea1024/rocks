#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 사용자 aggregate 칸의 종류다(Docs/Design/MaterialSystem 6.12절 개정 88, UE
// EMaterialAggregateAttributeType — RE/Public/Materials/MaterialAggregate.h:14–50). 값 번호·이름은
// UE와 같다. 저장 형식이라 바꾸지 않는다. 화면에는 UE 제품 이름 대신 Rocks 이름을
// 보인다(SubstrateData → "Surface", 19.5절 개정 145).
//
// 번역 IR 형: Bool n → bool n, UInt n → uint n, Float n·Normal → float n·float3, ShadingModel →
// uint, MaterialAttributes → 속성 집합, SubstrateData → 표면, Aggregate → 칸의 중첩 aggregate.
namespace rocks::material {

ROCKS_ENUM()
enum class MaterialAggregateAttributeType : uint8 {
    Bool1 = 0,
    Bool2 = 1,
    Bool3 = 2,
    Bool4 = 3,
    UInt1 = 4,
    UInt2 = 5,
    UInt3 = 6,
    UInt4 = 7,
    Float1 = 8,
    Float2 = 9,
    Float3 = 10,
    Float4 = 11,
    // float3이고 기본값이 머티리얼 노멀 공간을 따른다(접선 공간이면 (0, 0, 1), 아니면 정점 노멀).
    Normal = 12,
    // shading model 번호다(기본값 DefaultLit).
    ShadingModel = 13,
    // 속성 집합이다(기본값 빈 기록).
    MaterialAttributes = 14,
    // 표면이다(기본값 기본 표면).
    SubstrateData ROCKS_ENUMERATOR(DisplayName = "Surface") = 15,
    // 칸의 aggregate 참조가 정하는 중첩 aggregate다.
    Aggregate = 16
};

} // namespace rocks::material
