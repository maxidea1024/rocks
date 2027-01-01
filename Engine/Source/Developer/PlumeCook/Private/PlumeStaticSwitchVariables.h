#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeSystemRendererEntry.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// renderers[at] 렌더러(Sprite·Ribbon·Mesh)의 static bool binding마다 변수 모드 컴파일 값을 out에
// 둔다(out은 binding 수만큼, 먼저 비운다 —
// Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절 "값 정하기"). 변수
// 모드(staticValue 없음, staticVariableName 있음)가 아닌 binding과 풀리지 않는 binding은 빈 값이다.
// 이름은 PU6a 풀이 규칙(렌더러 소스 모드와 그 slot 이미터 이름 — PlumeSetBindingName)으로 정해
// PlumeResolveStaticBool로 푼다.
//
// 같은 렌더러 객체가 다른 칸에도 있으면(두 slot이 같은 사본을 가리킴) 그 칸들의 값과 견준다.
// 다르면 그 binding은 빈 값이고 conflict가 참이다(한 저장 칸은 두 값을 가질 수 없다 — PUD446
// Conflict와 같다). 머티리얼 매개변수가 없는 종류면 out은 빈다. 쿠킹 처리기와 저장 칸 다시 고치기가
// 같은 판정을 쓴다.
//
// 오류: 이름 pool 없음 InvalidArgument, 빌리기·이름 읽기·풀기 오류, 할당 실패. 스레드: Registry
// 소유 스레드.
Result<void> PlumeResolveStaticSwitchVariables(ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               const PlumeCompiledSystemData& compiled,
                                               Span<const Name> slotNames,
                                               Span<const PlumeSystemRendererEntry> renderers,
                                               usize at, Array<Optional<bool>>& out,
                                               bool& conflict) noexcept;

} // namespace rocks
