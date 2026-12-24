#pragma once

#include <Plume/PlumeRibbonGeneration.h>

namespace rocks {

class ParticleBuffer;
class PlumeRibbonLayout;
struct PlumeRibbonGenerationConfig;
struct PlumeRibbonUvSettings;

// PlumeGenerateRibbonVertexData의 입력이다(Docs/Design/Plume/10-Renderers/
// 10.15-Pu7bRibbonVertexData.ko.md 10.15.2·10.15.5절).
// - particles: 이미터의 현재 입자 버퍼.
// - layout: 같은 입자 layout으로 푼 Ribbon layout(열 번호가 버퍼 밖이면 InvalidArgument).
// - config: PlumeMakeRibbonGenerationConfig 결과.
// - uv0·uv1: 렌더러의 UV 설정.
// - minSegmentLength: 이보다 가까운 점은 건너뛴다(0보다 커야 한다 — UE
//   fx.Niagara.Ribbon.MinSegmentLength).
//
// 사용 예:
//   const PlumeRibbonGenerationInput input(buffer, ribbon.layout, ribbon.generation, ribbon.uv0,
//                                          ribbon.uv1);
//
// 수명: 참조는 PlumeGenerateRibbonVertexData가 돌아올 때까지만 쓴다.
struct PlumeRibbonGenerationInput {
    PlumeRibbonGenerationInput(const ParticleBuffer& particlesValue,
                               const PlumeRibbonLayout& layoutValue,
                               const PlumeRibbonGenerationConfig& configValue,
                               const PlumeRibbonUvSettings& uv0Value,
                               const PlumeRibbonUvSettings& uv1Value) noexcept
        : particles(particlesValue), layout(layoutValue), config(configValue), uv0(uv0Value),
          uv1(uv1Value) {
    }

    const ParticleBuffer& particles;
    const PlumeRibbonLayout& layout;
    const PlumeRibbonGenerationConfig& config;
    const PlumeRibbonUvSettings& uv0;
    const PlumeRibbonUvSettings& uv1;
    float minSegmentLength = PlumeRibbonMinSegmentLength;
};

} // namespace rocks
