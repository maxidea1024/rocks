#pragma once

#include "BakeMaterialCollection.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Object/AssetId.h>

// 머티리얼 조합 하나의 값이다(Docs/Design/Ignis 14.9.3절 "파라미터 표와 연결"·"컬렉션"). 번역은
// variantHash가 같은 조합이 나눠 쓰지만 이 값은 조합마다 따로다(파라미터 기본값·인스턴스 override·
// 소유 에셋은 그 해시 밖이다). BuildBakeMaterialValues가 게임 스레드에서 만들고, 만든 뒤에는 평가
// 작업들이 읽기만 한다.
namespace rocks::bake_material {

// slotSources의 "텍스처 없음"이다.
inline constexpr uint32 NoBakeTextureSource = NumericLimits<uint32>::Max();

struct BakeMaterialValues {
    explicit BakeMaterialValues(Allocator& allocator) noexcept
        : parameters(allocator), program(allocator), constants(allocator), slotTextures(allocator),
          slotSources(allocator), slotExtents(allocator), collections(allocator),
          collectionVectors(allocator) {
    }

    BakeMaterialValues(const BakeMaterialValues&) = delete;
    BakeMaterialValues& operator=(const BakeMaterialValues&) = delete;

    // 인스턴스 사슬 override를 덮은 파라미터 표다(값은 defaults — 상수 블록 평가의 입력).
    Array<material::MaterialParameterInfo> parameters;
    // 상수 프로그램이다(artifact의 상수 부분만 —
    // floatVectors·constants·program·parameters·textures. parameters 번호는 위 표를 가리킨다).
    material::MaterialArtifact program;
    // 상수 블록 float다. 텍스처 크기를 안 뒤 EvaluateBakeMaterialConstants가 채운다(그 전에는
    // 비었다).
    Array<float> constants;
    // 번역 텍스처 slot(IrModule::Textures 순)마다의 텍스처 에셋이다. 파라미터 slot은 override를
    // 반영하고, 값이 없으면 번역의 기본 텍스처다. 비어 있거나 열지 못한 텍스처는 null이다.
    Array<AssetId> slotTextures;
    // slot마다의 텍스처 검사 결과 번호(ExtractState::materialTextures)와 크기다. 텍스처 검사
    // (ResolveMaterialTextures — 14.9.4절)가 굽기가 닿는 slot만 채운다. 나머지와 쓸 수 없는
    // 텍스처는 NoBakeTextureSource와 크기 0이다.
    Array<uint32> slotSources;
    Array<material::MaterialTextureExtent> slotExtents;
    // 번역 컬렉션(IrModule::Collections 순)과 그 기본값(base 상속을 펼친 layout 순 float4)이다.
    Array<BakeMaterialCollection> collections;
    Array<Vec4> collectionVectors;
    // 인스턴스 사슬이 덮어쓴 subsurface profile이다(없으면 빈 값). 굽기는 있는지만 본다(profile
    // 근사 판정 — 결정 IGD53).
    AssetId overriddenProfile;
};

} // namespace rocks::bake_material
