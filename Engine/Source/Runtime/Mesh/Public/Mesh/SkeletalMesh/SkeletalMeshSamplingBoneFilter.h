#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 표본 영역에 뼈(와 그 뼈에 묶인 삼각형)를 넣거나 빼는 필터다(UE
// FSkeletalMeshSamplingRegionBoneFilter — Docs/Design/Plume/09-DataPorts/
// 09.21.7-Pu8g4Foundation.ko.md). 메시에 없는 뼈 이름은 쿠킹이 Warning을 남기고 건너뛴다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshSamplingBoneFilter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Bone Filter") Name boneName;
    // 참이면 뼈를 넣고, 거짓이면 뺀다.
    ROCKS_PROPERTY(Edit, Category = "Bone Filter",
                   Help = "If true, this filter will include bones. If false, it will exclude "
                          "them.")
    bool includeOrExclude = true;
    // 참이면 그 뼈의 모든 자손에도 걸린다.
    ROCKS_PROPERTY(Edit, Category = "Bone Filter",
                   Help = "If true, this filter will apply to all children of this bone as well.")
    bool applyToChildren = true;
};

} // namespace rocks
