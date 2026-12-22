#pragma once

#include <Core/Memory/Allocator.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisRunner/BakeRunDesc.h>

namespace rocks::ignis {

// 장면 파일 하나를 굽는다(Docs/Design/Ignis 14.10.12절). 결과는 결과 폴더의 단위 파일,
// result.rigr, diagnostics.json이다. 실패의 이유는 diagnostics.json에 남는다.
//
// 예:
//   const BakeWorkerExit exit = RunBake({.scenePath = "Saved/Ignis/scene.risc",
//                                        .outDirectory = "Saved/Ignis/out"}, allocator);
//
// - 끝난 단위 파일이 같은 조건이면 다시 계산하지 않는다. 취소하고 다시 구운 결과는 한 번에 구운
//   결과와 byte가 같다.
// - 스레드를 스스로 만들고 끝나기 전에 모두 없앤다.
// - allocator: 여러 스레드의 할당과 해제를 지원해야 한다.
ROCKS_IGNISRUNNER_API BakeWorkerExit RunBake(const BakeRunDesc& desc,
                                             Allocator& allocator) noexcept;

} // namespace rocks::ignis
