#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeRendererParameterSourceKind.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 렌더러 매개변수 이름 하나를 어떻게 읽는가다(PlumeRendererParameterReader::Build 결과 — Docs/
// Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.2절).
// - slot: layout 매개변수 원소의 slot.
// - type: 근원 타입(InstanceAttribute·User·Engine).
// - variable: 인스턴스 속성의 열 배치(name은 비운다 — 리더가 layout을 가리키지 않게).
// - engine: 엔진 값(Engine).
// - userName: User 이름(User — ResolveUsers가 저장소에서 찾는다).
//
// 수명: userName은 allocator에서 빌린다.
struct PlumeRendererParameterRead {
    explicit PlumeRendererParameterRead(Allocator& allocator) noexcept : userName(allocator) {
    }

    uint32 slot = 0;
    PlumeRendererParameterSourceKind kind = PlumeRendererParameterSourceKind::Default;
    PlumeTypeId type;
    PlumeDataSetVariable variable;
    PlumeEngineValue engine = PlumeEngineValue{};
    String userName;
};

} // namespace rocks
