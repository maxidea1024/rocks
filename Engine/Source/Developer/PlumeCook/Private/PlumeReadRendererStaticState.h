#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeSystemRenderers.h>

#include "PlumeRendererStaticState.h"

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 시스템 emitters 순서대로 slot 이름을 out에 둔다(이전 내용은 지운다 — 시스템 Borrow는 이 호출
// 동안만). 렌더러 판정이 Emitter. 이름을 풀 때 쓴다. 오류: 빌리기 오류, 할당 실패.
Result<void> PlumeCollectSlotNames(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle system, Array<Name>& out) noexcept;

// 렌더러 하나의 enabled·binding·저장 칸을 읽고, 묶였으면 PlumeResolveStaticBool로 컴파일 값을
// 푼다(emitterName은 그 slot의 이미터 이름 — 10.19.4.3절). 쿠킹 제외와 저장 칸 다시 고치기가 같은
// 판정을 쓴다. 오류: 빌리기 오류, 풀기 오류(InvalidArgument 등).
Result<void> PlumeReadRendererStaticState(ObjectRegistry& registry,
                                          const ObjectAccessContext& access, ObjectHandle renderer,
                                          const PlumeCompiledSystemData& compiled,
                                          StringView emitterName,
                                          PlumeRendererStaticState& out) noexcept;

// 시스템의 쿠킹 범위 렌더러(CollectPlumeSystemRenderers)를 renderers에, 그 판정 입력을 같은 차례로
// states에, slot 이름을 slotNames에 둔다(셋 다 먼저 비운다). 같은 렌더러 객체가 여러 칸에 나오면
// (두 slot이 같은 사본을 가리킴, 한 목록에 두 번) slot마다 이름이 달라 compiled가 다를 수 있다.
// 다르면 그 객체의 모든 칸에서 compiled를 비우고 sharedConflict를 켠다 — 한 저장 칸이 두 값을 가질
// 수 없으므로 풀리지 않은 값(PUD446 Conflict)으로 본다. 쿠킹 제외·저장 칸 다시 고치기가 같은
// 판정을 쓴다. 오류: 빌리기 오류, 풀기 오류, 할당 실패.
Result<void> PlumeReadSystemRendererStaticStates(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle system,
    const PlumeCompiledSystemData& compiled, Array<Name>& slotNames,
    Array<PlumeSystemRendererEntry>& renderers, Array<PlumeRendererStaticState>& states) noexcept;

} // namespace rocks
