#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeCook/PlumeRendererStaticValueChange.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 시스템 렌더러의 저장 칸을 컴파일 결과(compiled — 이 시스템을 컴파일한 결과 형식,
// PlumeSystemCookProcessor::Compile)와 맞춘다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.4.4·10.19.5절). 범위는 쿠킹 제외·저장 태그와 같다
// (CollectPlumeSystemRenderers — 켜진 slot의 고른 판, 시스템 패키지 안 사본).
// - resolvedStaticEnabled: enabledBinding이 묶였고 static 값이 Resolved면 그 값, 아니면 빈 칸이다.
// - Sprite·Ribbon·Mesh static bool binding의 resolvedStaticValue: 변수 모드(staticValue 없음,
//   staticVariableName 있음)이고 풀리면 그 값, 아니면 빈 칸이다(PlumeResolveStaticSwitchVariables).
// - 같은 렌더러 객체가 여러 slot에 있고 slot마다 값이 다르면 빈 칸이다(Conflict).
// 저장 값과 다른 칸마다 changes 끝에 바뀜 하나를 더하고(같은 렌더러 객체는 한 번), apply가 참이면
// 칸을 바꾼다(저장은 부른 쪽이 한다 — 편집기는 편집 기록으로 감싼다). changes는 먼저 비운다.
//
// 사용 예(명령 plume-refresh-static-values):
//   Array<PlumeRendererStaticValueChange> changes(allocator);
//   if (auto refreshed = PlumeRefreshRendererStaticValues(registry, access, system, compiled,
//                                                         apply, changes);
//       !refreshed) { return refreshed; }
//   if (apply && !changes.IsEmpty()) { set.Save(id, lock, {}, &warnings, &failure); }
//
// 오류: 시스템·렌더러 빌리기 오류, 풀기 오류, 할당 실패, 에디터 데이터 없는 구성 Unsupported.
// 실패하면 그 전 렌더러의 칸은 바뀌어 있을 수 있다(apply일 때). 스레드: Registry 소유 스레드.
ROCKS_PLUMECOOK_API Result<void>
PlumeRefreshRendererStaticValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle system, const PlumeCompiledSystemData& compiled,
                                 bool apply,
                                 Array<PlumeRendererStaticValueChange>& changes) noexcept;

} // namespace rocks
