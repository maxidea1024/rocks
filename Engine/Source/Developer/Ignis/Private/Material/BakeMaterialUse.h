#pragma once

#include <Base/Types.h>

// 머티리얼을 굽기가 쓰는 용도다(Docs/Design/Ignis 14.13.3절). 용도마다 쓰는 진입점 결과(뿌리)와
// 문맥 값 규칙이 다르다. 같은 에셋을 두 용도로 함께 쓸 수 있다.
namespace rocks::bake_material {

enum class BakeMaterialUse : uint8 {
    // 메시의 표면이다: 표면 채널(albedo·발광·노멀·투과)을 만든다. 번역 대상은 lightBake다.
    Surface = 0,
    // CapturedScene 하늘의 볼륨 구름이다: 추적이 표본점마다 매질 값을 읽는다. 번역 대상은 보통
    // 렌더링과 같다(lightBake 거짓).
    Cloud = 1,
    // CapturedScene 하늘의 sky 재질이다: 하늘 광선이 닿은 점마다 발광을 읽는다(14.14절). 번역
    // 대상은 보통 렌더링과 같다.
    Sky = 2,
    // HLOD가 소스 메시를 대신할 텍스처를 만든다(14.9.12절): 점마다 표면 값과 네 채널을 읽는다. 번역
    // 대상은 proxyBake다.
    Hlod = 3
};

} // namespace rocks::bake_material
