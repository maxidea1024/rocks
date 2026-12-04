#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Meta/Annotations.h>

// static 변형 인스턴스의 쿠킹 데이터다(Docs/Design/MaterialSystem 12.9절 MS6b 4항, UE
// UMaterialInstance::StaticPermutationMaterialResources — 자기 셰이더 맵). 형식은 Material의 같은
// 이름 필드와 같다: 텍스처·컬렉션 번호는 루트 Material의 referencedTextures·parameterCollections
// 번호이고, 파라미터 키 소유는 루트 그래프 기준이다.
//
// 사용 예(로드 — 비었으면 변형이 아니다):
//   if (!instance.staticPermutation.artifacts.IsEmpty()) { /* 자기 artifact */ }
//
// 에디터 패키지에서는 빈다(쿠킹 처리기가 쓰기 동안만 채운다).
namespace rocks {

ROCKS_STRUCT()
struct MaterialStaticPermutation {
    ROCKS_GENERATED_BODY()

    explicit MaterialStaticPermutation(Allocator& allocator) noexcept
        : parameters(allocator), artifacts(allocator), formatArtifacts(allocator) {
    }

    // 변형 파라미터 표다(ParameterKey 순 — 자기 static 설정에서 닿는 파라미터).
    ROCKS_PROPERTY() Array<material::MaterialParameterInfo> parameters;
    // 번역 결과마다 하나다(정규 byte가 같은 결과는 하나).
    ROCKS_PROPERTY() Array<material::MaterialArtifact> artifacts;
    // (셰이더 형식, 품질) → artifact 번호다(대상 순).
    ROCKS_PROPERTY() Array<material::MaterialFormatArtifact> formatArtifacts;
};

} // namespace rocks
