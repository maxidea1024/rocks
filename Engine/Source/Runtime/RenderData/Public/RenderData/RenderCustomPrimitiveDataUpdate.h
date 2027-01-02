#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

// 머티리얼이 번호로 읽는 물체의 값(custom primitive data)의 최대 수다(UE
// FCustomPrimitiveData::NumCustomPrimitiveDataFloats).
inline constexpr uint32 RenderMaxCustomPrimitiveData = 36;

// 물체의 custom primitive data를 통째로 바꾼다(Docs/Design/Renderer 58.2절). 인스턴스를 다시 만들지
// 않아, 그 값으로 정점을 미는 머티리얼의 velocity가 움직임을 담는다. 비유한 값은 0이 되고
// RenderMaxCustomPrimitiveData개 뒤는 버린다. 비면 모든 번호가 0이다. 장면이 복사한다(packet arena
// 수명).
//
// 사용 예: 0번에 밝기를 준다.
//   const float values[] = {0.5f};
//   const RenderCustomPrimitiveDataUpdate update{instance, values};
//   changes.customPrimitiveDataUpdates = Span<const RenderCustomPrimitiveDataUpdate>(&update, 1);
struct RenderCustomPrimitiveDataUpdate {
    RenderInstanceId id;
    Span<const float> values;
};

} // namespace rocks::render
