#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrModule.h>

#include "WholeResidentTexture.h"

namespace rocks::material {

// 상주한 mip만으로는 옳게 읽을 수 없는 텍스처 slot을 모두 찾는다(Docs/Design/TextureStreaming
// 5.8.1절). module의 값·텍스처·Custom 함수 표만 읽는다. 한 노드를 여러 문맥에서 번역했으면
// 같은 항목이 여러 번 나온다. 오류: 값이 표 밖을 가리키면 InvalidArgument, 할당 실패.
//
// 사용 예:
//   Array<WholeResidentTexture> found(allocator);
//   if (auto searched = FindWholeResidentTextures(module, found); !searched) { return searched; }
Result<void> FindWholeResidentTextures(const IrModule& module,
                                       Array<WholeResidentTexture>& out) noexcept;

} // namespace rocks::material
