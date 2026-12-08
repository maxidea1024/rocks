#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Material/MaterialAggregateAttribute.h>
#include <Object/StructRefArray.h>

// 사용자 aggregate 에셋이다(Docs/Design/MaterialSystem 4.2절·6.12절 개정 88, UE UMaterialAggregate
// — RE/Public/Materials/MaterialAggregate.h:80–103). C 구조체처럼 이름 있는 칸을 묶은 머티리얼 값
// 형을 정한다. 그래프의 Aggregate 노드(kind UserDefined)가 userAggregate로 참조한다.
//
// 쿠킹 데이터는 없다: 번역만 칸 배치를 읽으므로 모든 필드가 EditorOnly이고 Build 의존으로만
// 다룬다(함수와 같다). 칸 이름이 비거나 겹치거나 중첩 참조가 순환이면 그 aggregate를 쓰는 번역이
// 노드 위치에서 진단한다(UE처럼 조용히 지우지 않는다).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_MATERIAL_API MaterialAggregate final : public Asset {
    ROCKS_GENERATED_BODY()

public:
#if ROCKS_WITH_EDITOR_DATA
    explicit MaterialAggregate(Allocator& allocator) noexcept : attributes(allocator) {
    }
#else
    explicit MaterialAggregate(Allocator&) noexcept {
    }
#endif

#if ROCKS_WITH_EDITOR_DATA
    // 칸 목록이다(순서가 칸 번호다).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Material Aggregate", ElementTitle = "name")
    StructRefArray<MaterialAggregateAttribute> attributes;
#endif
};

} // namespace rocks
