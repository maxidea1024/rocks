#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ClassRef.h>

namespace rocks {

class TypeRegistry;

// ResolveWorldSettingsClass 실패 원인이다(로그 문구를 고르는 쪽이 쓴다). parse는 클래스 이름 해석
// 실패의 종류(ParseClassReferenceText — None이면 해석은 됐다), uninspectable은 스키마를 얻지
// 못함, abstract는 추상 클래스다.
struct WorldSettingsClassFailure {
    ClassReferenceTextFailure parse = ClassReferenceTextFailure::None;
    bool uninspectable = false;
    bool abstract = false;
};

// 프로젝트 WorldSettings 클래스 이름(WorldClassesSettings::worldSettingsClass — 타입 도구 이름 또는
// TypeId 텍스트)을 Level에 둘 수 있는 클래스로 푼다(Docs/Design/WorldSettings 2.6절, RocksStrata
// 41.3절 4). Engine 시작과 Strata 셸이 같이 부른다. 로그는 남기지 않는다 — 부르는 쪽이 failure로
// 원인을 적는다(Engine은 시작 실패, 셸은 알린 뒤 WorldSettings — 41.2절 D3).
//
// 사용 예:
//   WorldSettingsClassFailure why{};
//   auto type = ResolveWorldSettingsClass(types, classes.worldSettingsClass.View(), &why);
//   if (!type) { /* why.parse·why.abstract로 Error 로그 */ }
//
// 반환: 빈 이름·`none`은 WorldSettings, 아니면 푼 클래스다. 오류: 형식 아님·클래스 아님·파생 아님
// InvalidArgument, 미등록 NotFound(이유 parse), 스키마 조회 오류는 그 오류(uninspectable), 추상
// InvalidArgument(abstract). failure는 선택이다.
ROCKS_WORLD_API Result<TypeId>
ResolveWorldSettingsClass(TypeRegistry& types, StringView className,
                          WorldSettingsClassFailure* failure = nullptr) noexcept;

// ResolveWorldSettingsClass 실패 원인의 영어 설명이다(Error 로그의 {Reason} — 예: "the class is
// abstract; set a concrete class derived from WorldSettings"). 반환 문자열은 정적이다.
ROCKS_WORLD_API const char*
WorldSettingsClassFailureReason(const WorldSettingsClassFailure& failure) noexcept;

} // namespace rocks
