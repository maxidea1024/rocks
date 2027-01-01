#pragma once

#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderScene.h>

namespace rocks::render {

// 행의 section들이 쓰는 머티리얼에서 모은 값이다. RenderScene이 원래 머티리얼과 Polyte 대체
// 머티리얼에 같은 규칙을 쓴다.
struct SectionMaterialSummary {
    // 켜진 WPO와 최대 변위(cm)다. 변위는 WPO가 없는 머티리얼의 값도 센다(UE
    // bAnyMaterialHasWorldPositionOffset·MaxWPOExtent).
    bool worldOffsetActive = false;
    // 인스턴스의 설정이나 거리와 상관없이 WPO를 늘 평가하는 머티리얼이 있다.
    bool worldOffsetAlways = false;
    float largestWorldOffset = 0.0f;
    // 변위 머티리얼이 표면을 미는 가장 긴 거리(인스턴스 배율 1의 cm)다.
    float displacementReach = 0.0f;
    bool pixelAnimation = false;
    // 화소의 모양이 시간이나 카메라에 따라 달라진다(MaterialShaderTraits::animatesPixelShape).
    bool animatesPixelShape = false;
    // 거리장 구성이다(Renderer 37.5b절 1).
    bool hasOpaque = false;
    bool hasExcluded = false;
    // 모든 section을 불투명이나 마스크로 그릴 수 있어야 Polyte로 그린다(UE
    // Nanite::IsSupportedMaterial — 한 section이라도 아니면 인스턴스 전체가 대체 메시다).
    bool polyteSupported = true;
    bool hasMasked = false;
    bool hasPolyteShaders = true;

    // section 하나가 그리는 머티리얼을 더한다. evaluatesWorldOffset은 인스턴스의 설정이다.
    void Add(const RenderMaterial& material, bool evaluatesWorldOffset) noexcept;

    // 어느 쪽으로 그려도 맞게 other의 움직임을 합친다: WPO, 변위, 화소 애니메이션과 모양.
    void MergeMotion(const SectionMaterialSummary& other) noexcept;

    // 켜진 WPO의 최대 변위다. 꺼졌거나 제한이 없으면 0이다.
    float WorldOffsetExtent() const noexcept {
        return worldOffsetActive ? largestWorldOffset : 0.0f;
    }

    bool HasDistanceField() const noexcept {
        return hasOpaque && !hasExcluded;
    }

    PolyteMaterials Polyte() const noexcept {
        if (!polyteSupported) {
            return PolyteMaterials::Unsupported;
        }

        return hasMasked ? PolyteMaterials::Masked : PolyteMaterials::Opaque;
    }
};

} // namespace rocks::render
