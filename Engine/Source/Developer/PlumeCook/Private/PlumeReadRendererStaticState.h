#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>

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

} // namespace rocks
