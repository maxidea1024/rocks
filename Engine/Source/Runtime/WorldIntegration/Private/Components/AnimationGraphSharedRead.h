#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>

namespace rocks {

struct ComponentAssetReady;

// 로드 통지 안에서, 같은 그래프 객체의 재생 자료를 찾고 없으면 읽어서 나눠 쓰게
// 넣는다(EngineRuntime 33.5절). 오류: 그래프가 아니면 TypeMismatch, ReadAnimationGraphData의 오류,
// 할당 실패.
Result<SharedPtr<const AnimationGraphShared>>
ReadAnimationGraphShared(const ComponentAssetReady& ready) noexcept;

} // namespace rocks
