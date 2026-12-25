#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 컴파일 결과의 구역 종류다(Docs/Design/Plume/04-AssetModel.ko.md 4.6·4.11.4절). 값은
// 형식에 그대로 쓰이므로 바꾸지 않는다(바꾸면 형식 버전을 올린다).
enum class PlumeCompiledSection : uint32 {
    SystemScripts = 1,
    EmitterScripts = 2,
    ParticleLayouts = 3,
    SystemLayout = 4,
    ParameterLayouts = 5,
    PortBindings = 6,
    LiveConstants = 7,
    RendererBindings = 8,
    Stats = 9,
    // 이벤트 생성기·처리기·이미터 실행 순서다(형식 6 — Docs/Design/Plume/08-Simulation/
    // 08.21-Pu5gEvents.ko.md 8.21.4절).
    EventGenerators = 10,
    EventHandlers = 11,
    EmitterOrder = 12,
    // 시스템 단계 static 변수 기록이다(형식 7 — 선택 구역, Docs/Design/Plume/10-Renderers/
    // 10.17-Pu7dMeshPrep.ko.md 10.17.2절).
    StaticVariables = 13
};

// 구역 종류 수다(값 1..PlumeCompiledSectionCount).
inline constexpr uint32 PlumeCompiledSectionCount = 13;

} // namespace rocks
