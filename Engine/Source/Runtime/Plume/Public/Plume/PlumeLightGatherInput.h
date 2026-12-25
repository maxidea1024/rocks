#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Plume/PlumeRendererParameterValue.h>

namespace rocks {

class ParticleBuffer;
class PlumeLightLayout;
struct PlumeLightGatherSettings;

// PlumeGatherLights의 입력이다(Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md
// 10.16.4절).
// - settings: 실행 설정의 Light 설정 사본.
// - layout: 같은 입자 layout으로 푼 Light layout.
// - particles: 이미터의 현재 입자 버퍼(없으면 광원 0개 — 두 모드 모두, UE와 같다).
// - parameters: layout ParameterBindings() 차례의 매개변수 값(PlumeRendererParameterReader::Read
//   결과).
// - simToWorld: PlumeLightSimToWorld 결과.
// - sourcePrimitive: 광원 번호의 소스 primitive 번호(UE SourcePrimitiveId).
// - rendererEnabled: 렌더러 enabled binding 값(binding이 없으면 참, 리더 값 Value면 그 bool, Zero면
//   거짓 — UE IsRendererEnabled).
//
// 사용 예:
//   PlumeLightGatherInput input(light.gather, light.layout);
//   input.particles = buffer;
//   input.parameters = values.View();
//
// 수명: 참조·포인터·Span은 PlumeGatherLights가 돌아올 때까지만 쓴다.
struct PlumeLightGatherInput {
    PlumeLightGatherInput(const PlumeLightGatherSettings& settingsValue,
                          const PlumeLightLayout& layoutValue) noexcept
        : settings(settingsValue), layout(layoutValue) {
    }

    const PlumeLightGatherSettings& settings;
    const PlumeLightLayout& layout;
    const ParticleBuffer* particles = nullptr;
    Span<const PlumeRendererParameterValue> parameters;
    Transform simToWorld;
    int32 sourcePrimitive = -1;
    bool rendererEnabled = true;
};

} // namespace rocks
