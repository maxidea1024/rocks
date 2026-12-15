#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <World/Navigation/NavAgentProperties.h>

namespace rocks {

class EnvQueryItemType;

// context가 준 값 묶음이다(UE FEnvQueryContextData — Docs/Design/AiRuntime 11.5절). valueType
// 형식의 값 numValues개가 rawData에 ValueSize 간격으로 놓인다. 빈 자료는 valueType이 null이다.
//
// 사용 예:
//   EnvQueryContextData data(allocator);
//   (void)EnvQueryItemTypePoint::SetContextHelper(data, Vec3d(0.0, 0.0, 0.0));
struct EnvQueryContextData {
    explicit EnvQueryContextData(Allocator& allocator) noexcept : rawData(allocator) {
    }

    const EnvQueryItemType* valueType = nullptr;
    int32 numValues = 0;
    Array<uint8> rawData;
    // navigation data 고르기 값이다(Docs/Design/AiRuntime 12.3절 — UE NavigationData context의
    // Actor 대신 agent 값). 있으면 값이 0개여도 준비가 참이다.
    Optional<NavAgentProperties> navigationData;
};

} // namespace rocks
