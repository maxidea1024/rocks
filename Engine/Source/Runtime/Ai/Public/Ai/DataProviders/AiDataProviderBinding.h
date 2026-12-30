#pragma once

#include <Ai/DataProviders/AiDataProvider.h>
#include <Ai/DataProviders/AiDataProviderBindContext.h>
#include <Ai/DataProviders/AiDataProviderValues.h>
#include <Core/Optional.h>
#include <Object/InstancedStruct.h>

namespace rocks {

// binding 설정을 묶어 값 셋을 만든다(UE FAIDataProviderValue::BindData — Docs/Design/AiRuntime
// 11.3절). binding이 비었으면 빈 값(정적 값을 쓰라는 뜻)이다. 묶지 못하면(World 없음, AiSystem
// 없음, 등록 안 된 설정 형식, binder 실패) 원인을 Error로 남기고 빈 값이다 — 값 struct가 기본값을
// 쓴다.
//
// 사용 예:
//   const Optional<AiDataProviderValues> bound = BindAiDataProvider(context, value.binding);
//   const float radius = bound.HasValue() ? bound.Value().floatValue : value.defaultValue;
ROCKS_AI_API Optional<AiDataProviderValues>
BindAiDataProvider(const AiDataProviderBindContext& context,
                   const InstancedStruct<AiDataProvider>& binding) noexcept;

} // namespace rocks
