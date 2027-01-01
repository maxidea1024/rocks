#pragma once

#include <Base/Types.h>

// 노드 속성 에셋 참조의 역할이다(Docs/Design/MaterialSystem 19.4.3절 "참조 선언" — 12.8절 MS3c).
// Build 의존 hook과 쿠킹 입력 모으기가 이 역할로 대상을 다룬다.
namespace rocks::material {

enum class MaterialAssetReferenceRole : uint8 {
    // 텍스처 에셋(Texture 파생 — referencedTextures, 텍스처 사실).
    Texture = 0,
    // 머티리얼 함수(MaterialFunctionBase — Build 의존, 그래프 펼침).
    Function = 1,
    // 다른 머티리얼(MaterialSample — Build 의존, 그래프 펼침).
    Material = 2,
    // 색 커브(ColorCurveAsset — Build 의존, 번역이 평가).
    ColorCurve = 3,
    // 색 커브 atlas(ColorCurveAtlas — Build 의존 행 목록이자 텍스처).
    CurveAtlas = 4,
    // 파라미터 컬렉션(ParameterCollection — Hard, layout).
    Collection = 5,
    // 사용자 aggregate(MaterialAggregate — Build 의존, 번역이 칸 배치를 읽는다, 6.12절 개정 88).
    Aggregate = 6,
    // subsurface profile(SubsurfaceProfile — Hard, 렌더러 profile 표 행 — Renderer 32.6.5절).
    SubsurfaceProfile = 7,
    // sparse volume texture(SparseVolumeTexture 파생 — Hard, referencedSparseVolumeTextures,
    // 6.14절 MS12).
    SparseVolumeTexture = 8,
    // toon profile(ToonProfile — Hard, 렌더러 profile 테이블 행 — ToonShading 4.2절).
    ToonProfile = 9,
    // 물리 재질(PhysicalMaterial — Hard, referencedPhysicalMaterials, 21.5절). 번역은 내용을 읽지
    // 않고 출력 번호와 재질을 짝지운 목록만 만든다(MaterialCustomOutputKind::assetField). 지형 물리
    // 재질 출력은 충돌 쿠킹이 노드를 직접 읽어 짝지운다(Docs/Design/Terrain 14.6.3절).
    PhysicalMaterial = 10,
    // specular profile(SpecularProfile — Hard, 렌더러 profile 테이블 행 — LayeredSurface 12.3절).
    SpecularProfile = 11,
    // 이 테이블이 클래스를 모르는 에셋(확장 모듈의 노드 — 지형 TerrainGrassType). 참조 선언이
    // 클래스를 준다(MaterialAssetReferenceField::assetType). Build 의존이고 번역은 내용을 읽지
    // 않는다. 클래스는 그 참조를 읽는 쪽이 확인한다(Docs/Design/Terrain 6.8.1절).
    Opaque = 12,
    // 런타임 가상 텍스처(RuntimeVirtualTexture — Hard, referencedVirtualTextures,
    // Docs/Design/VirtualTexture 7.5절).
    VirtualTexture = 13,
    // 글꼴(Font — Build 의존). 번역은 참조 선언의 pageField가 정한 페이지 텍스처를
    // 읽는다(6.15절).
    Font = 14
};

// 마지막 역할이다(등록 검사의 범위).
inline constexpr MaterialAssetReferenceRole LastMaterialAssetReferenceRole =
    MaterialAssetReferenceRole::Font;

} // namespace rocks::material
