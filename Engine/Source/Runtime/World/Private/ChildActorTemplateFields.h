#pragma once

#include <Object/PropertyBagTypes.h>
#include <Object/TypeLease.h>
#include <Serialization/Record.h>

// 자식 Actor 템플릿이 담는 필드의 규칙이다(Docs/Design/EngineRuntime 47.12절). 수집과 쓰기가 같은
// 판정을 쓴다.
namespace rocks::child_actor_template {

// Transform 값에서 위치와 회전을 빼는 필드와, 클래스의 @tick이 덮는 필드의 도구 이름이다.
inline constexpr StringView RootTransformField = "relativeTransform";
inline constexpr StringView RootSocketField = "attachSocket";
inline constexpr StringView TickField = "tickSettings";
// Actor마다 다른 영속 ID다.
inline constexpr StringView EntityField = "entityGuid";

StringView FieldName(const FieldSchema& field) noexcept;

// 템플릿 값을 옮기는 Record의 한도다. 객체 그래프의 저장과 같다(Record의 기본 한도는 인스턴스가
// 많은 메시의 배열보다 작다).
RecordLimits TemplateRecordLimits() noexcept;

// lease 클래스의 index번째 필드를 템플릿에 쓸 수 있는지다. 실행 상태, 이벤트, 소유 구조, 영속
// ID와 편집기 전용 필드는 아니다. ReadOnly는 저장하는 값이므로 쓸 수 있다.
bool IsTemplateField(const TypeLease& lease, usize index) noexcept;

// field의 값을 담을 묶음 서술을 out에 쓴다. 묶음이 담지 못하는 형식이면 거짓이다. 객체 참조는
// 가리킬 World가 없으므로 담지 못한다. struct 안은 보지 않는다(PropertyBagLayouts::Acquire가 본다).
// 오류: 이름의 할당 실패.
Result<bool> DescribeField(const FieldSchema& field, PropertyBagPropertyDesc& out) noexcept;

// 저장된 desc가 지금 field의 형식과 같은지다(이름은 보지 않는다). 오류: 할당 실패.
Result<bool> MatchesField(Allocator& scratch, const FieldSchema& field,
                          const PropertyBagPropertyDesc& desc) noexcept;

} // namespace rocks::child_actor_template
