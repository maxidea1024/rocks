#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::exchange_detail {

// 필드의 타입이 전신 IK의 설정(RigFullBodyIkProperties의 goals, bones, rootPrePull)인지다.
bool IsExchangeRigBodyField(const FieldSchema& field) noexcept;

// UE 전신 IK의 설정의 덤프 value를 노드의 속성 name에 쓴다(Docs/Design/UnrealExchange 28.8절).
// value는 field의 타입에 따라 FPBIKEffector의 배열, FPBIKBoneSetting의 배열,
// FRootPrePullSettings다. 본의 이름이 없는 원소는 UE처럼 뺀다. 오류: 필드의 타입이 다르면
// TypeMismatch, 원소가 너무 많으면 CapacityExceeded, 할당 실패.
Result<void> WriteExchangeRigBodyProperty(nodegraph::NodePropertyWriter& writer,
                                          const FieldSchema& field, StringView name,
                                          JsonValue value, Allocator& allocator) noexcept;

} // namespace rocks::exchange_detail
