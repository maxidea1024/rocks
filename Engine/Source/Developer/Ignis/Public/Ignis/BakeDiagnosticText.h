#pragma once

#include <Ignis/BakeDiagnostic.h>
#include <Localization/Text.h>

namespace rocks {

// 굽기 진단의 문구다(Docs/Design/Ignis 14.16.5절). 명령의 출력과 에디터의 메시지 로그가 같은 문구를
// 쓴다. 코드 번호, 심각도, 가리키는 물체·에셋은 넣지 않는다. 부르는 쪽이 앞에 붙이거나 링크로
// 만든다.
//
// 예:
//   const Text line = FormatBakeDiagnostic(diagnostic);
//   // "The component has no lightmap coordinates, so it gets no lightmap."
//
// 뜻을 모르는 detail(새 판이 쓴 값)은 그 코드의 일반 문구가 된다. 실패하지 않는다. 메모리가
// 모자라면 빈 Text다.
ROCKS_IGNIS_API Text FormatBakeDiagnostic(const BakeDiagnostic& diagnostic) noexcept;

} // namespace rocks
