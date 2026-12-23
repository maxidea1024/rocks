#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 할당의 인스턴스 상자를 비출 수 있는 Static 광원의 번호를 오름차순으로 out에 쓴다. 에디터가 굽기
// 결과가 아직 맞는지 판정할 때 본다(Docs/Design/Ignis 9.6·11.3절). out의 앞 내용은 지운다.
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<void> ListRelevantStaticLights(const BakeScene& scene, uint32 allocation,
                                                          Array<uint32>& out) noexcept;

} // namespace rocks::ignis
