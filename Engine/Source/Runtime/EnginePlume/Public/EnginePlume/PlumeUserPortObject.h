#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
class PlumeSystem;

// 시스템의 DataPort User 매개변수 기본 객체를 찾는다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.7절). 실행 설정의 기본 User 포트(MakePlumeSystemRuntimeData)와
// 효과 컴포넌트 User 포트 override 사본(EffectComponent::UserPortOverride)이 함께 쓴다.
// PlumeParameterArchive 차례대로 Object·DataPort 등급 매개변수의 k번째가 userParameterObjects의
// k번째 원소이고, 이름(ASCII 대소문자 무시)이 name인 DataPort 매개변수의 원소를 돌려준다.
//
// 사용 예:
//   auto port = PlumeUserPortObject(system, *assets.Names(), "User.Px");
//   if (!port) { return Result<void>::Failure(port.Error()); }
//   if (port.Value().IsNull()) { /* 그 이름의 DataPort 매개변수가 없다 */ }
//
// - system: 에셋 Registry의 시스템 값(Borrow 범위 안에서 부른다).
// - names: 그 Registry의 name pool(매개변수 이름·타입 토큰을 푼다).
// - name: 찾을 매개변수 이름(쓴 그대로 — "User." 앞부분을 포함한다).
//
// 오류: 이름·타입 토큰을 풀지 못함은 그 오류, 등록되지 않은 타입 이름 NotFound, 원소 수가 Object·
// DataPort 매개변수 수보다 적음 CorruptData. 없는 이름은 빈 handle(성공)이다.
// 수명: 돌려준 handle은 system의 Registry 객체다(system을 쥔 동안 유효하다).
ROCKS_ENGINEPLUME_API Result<ObjectHandle>
PlumeUserPortObject(const PlumeSystem& system, NamePool& names, StringView name) noexcept;

} // namespace rocks
