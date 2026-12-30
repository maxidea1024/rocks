#pragma once

#include "EnvQueryTraceHelpers.h"

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvDirection.h>
#include <Ai/Eqs/EnvQueryDescribeContext.h>
#include <Ai/Eqs/EnvQueryTraceTypes.h>
#include <Base/Guid.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 시험 노드의 설명이 함께 쓰는 글이다(Docs/Design/AiRuntime 15.7.2절).
namespace rocks::eqs_text {

// 형식의 이름을 그대로 붙인다. 로그에 쓴다. 등록되지 않은 형식은 "unknown"이다.
void AppendTypeName(World& world, const Guid& type, StringBuilderBase& out) noexcept;

// context나 클래스의 짧은 이름이다. EnvQueryContextQuerier는 "Querier"다. 비었으면 "none"이다.
void AppendContext(const EnvQueryDescribeContext& context, const Guid& type,
                   StringBuilderBase& out) noexcept;

// 값이다. provider에 묶였으면 매개변수 이름이나 provider의 형식 이름이다.
void AppendValue(const EnvQueryDescribeContext& context, const AiDataProviderFloatValue& value,
                 StringBuilderBase& out) noexcept;
void AppendValue(const EnvQueryDescribeContext& context, const AiDataProviderBoolValue& value,
                 StringBuilderBase& out) noexcept;

// "from Querier"나 "to Querier"다. provider에 묶였으면 "from or to Querier (매개변수)"다.
void AppendFromOrTo(const EnvQueryDescribeContext& context,
                    const AiDataProviderBoolValue& fromContext, const Guid& type,
                    StringBuilderBase& out) noexcept;

// "[Querier to Item]"이나 "[Querier rotation]"이다.
void AppendDirection(const EnvQueryDescribeContext& context, const EnvDirection& direction,
                     StringBuilderBase& out) noexcept;

// trace가 쓰는 채널이나 profile의 이름이다. navmesh면 "navmesh"다.
void AppendTraceTarget(const EnvQueryDescribeContext& context,
                       const eqs_trace::EnvTraceRuntime& trace, StringBuilderBase& out) noexcept;

// "sphere (radius 10.00)" 같은 모양이다.
void AppendShape(EnvTraceShape shape, const Vec3d& extent, StringBuilderBase& out) noexcept;

} // namespace rocks::eqs_text
