#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/ParameterKey.h>
#include <Meta/Annotations.h>

// 머티리얼 파라미터 표의 항목 하나다(Docs/Design/MaterialSystem 12.8절 MS3d2 — UE cached expression
// data의 파라미터 목록). 쿠킹 처리기가 노드 값 hook으로 채우고, 인스턴스 override 해석(MS6)과
// artifact 파라미터 slot이 이 표를 번호로 본다. 수 파라미터(Scalar·Vector·DoubleVector — custom
// primitive data 파라미터 포함)와 텍스처 파라미터가 온다. 그룹·정렬 순위는 UE처럼 에디터 정보라
// 쿠킹 데이터에 두지 않는다(UE FMaterialCachedParameterEditorInfo). SVT 파라미터는 texture 칸을
// SVT 번호 공간으로 쓴다(6.14절 2항). 글꼴 파라미터는 페이지 텍스처를 가리키는 Texture 종류이고
// isFont가 켜져 있다(6.15절 5항). TextureCollection 파라미터는 선행(MPQ-TextureCollection)과 함께
// 기본 asset 칸을 더한다.
//
// 사용 예:
//   for (const MaterialParameterInfo& parameter : material.parameters) {
//       Show(parameter.name, parameter.defaults);
//   }
namespace rocks::material {

ROCKS_STRUCT()
struct MaterialParameterInfo {
    ROCKS_GENERATED_BODY()

    explicit MaterialParameterInfo(Allocator& allocator) noexcept : key(allocator) {
    }

    ROCKS_PROPERTY() ParameterKey key;
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() MaterialParameterType type = MaterialParameterType::Scalar;
    // custom primitive data 번호다(쓰지 않으면 NoPrimitiveDataIndex).
    ROCKS_PROPERTY() int32 primitiveDataIndex = NoPrimitiveDataIndex;
    // 수 기본값이다(성분 수만큼 — float도 double로).
    ROCKS_PROPERTY() double defaults[MaterialParameterComponents] = { 0.0, 0.0, 0.0, 0.0 };
    // 기본 에셋의 주인 번호 공간 번호다(없으면 NoMaterialReference). 종류가 번호 공간을 정한다:
    // Texture면 텍스처 표(Material::referencedTextures ++ 레이어 표), SparseVolumeTexture면 SVT
    // 표(Material::referencedSparseVolumeTextures ++ 레이어 표 — 6.14절 2항)다.
    ROCKS_PROPERTY() uint32 texture = NoMaterialReference;
    // 기본값을 정한 에셋이다: 노드가 든 머티리얼이나 함수, 함수 인스턴스가 바꾼 값이면 그
    // 인스턴스다. key.ownerAssetId는 함수 인스턴스로 부르면 늘 그 인스턴스다. 에디터가 고치는
    // 에셋의 값만 바꿔 보이는 데 쓴다(MaterialDraftDefault).
    ROCKS_PROPERTY() AssetId defaultOwner;
    // 글꼴 파라미터인가다. type은 Texture이고 texture는 글꼴 페이지의 텍스처다. 실행 중에 글꼴을
    // 바꾸는 쪽(ListMaterialFontParameters)이 보통 텍스처 파라미터와 구분하는 데 쓴다.
    ROCKS_PROPERTY() bool isFont = false;
};

} // namespace rocks::material
