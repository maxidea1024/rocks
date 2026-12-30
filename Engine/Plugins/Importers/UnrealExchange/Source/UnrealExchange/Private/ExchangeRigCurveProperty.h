#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::exchange_detail {

// UE rig의 곡선(FRuntimeFloatCurve의 덤프)을 노드의 속성 field(TangentCurve)에 쓴다
// (Docs/Design/UnrealExchange 28.8절). value가 수면 언제나 그 수인 곡선이다. 곡선 에셋을 가리키는
// 것은 읽지 않으므로 부르는 쪽이 먼저 본다. 오류: 곡선이 아니면 CorruptData, 할당 실패.
Result<void> WriteExchangeRigCurve(nodegraph::NodePropertyWriter& writer, StringView field,
                                   JsonValue value, Allocator& allocator) noexcept;

} // namespace rocks::exchange_detail
