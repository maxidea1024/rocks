#pragma once

#include "SandboxShowcase.h"
#include "SourceShowcase.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// showcase의 맵을 만든다. SandboxSource 모듈에만 있다.
//
// - packages: 에디터 패키지를 여는 집합이다. 지형 layer info의 에디터 값을 여기서 읽는다. 돌려준
//   객체보다 오래 산다.
// - capturePath: 화면을 남기는 실행의 PNG 경로다(`--capture`). null이 아니면 맵이 판정까지 하고
//   스스로 끝낸다. 맵이 그림을 더 남기면 이 이름 뒤에 말을 붙인다. 돌려준 객체보다 오래 산다.
// - tourStart: 카메라가 경로를 따라 나는 실행이면 시작할 시각(초)이다(`--showcase-tour`). 경로가
//   있는 맵(SkyCarrierValley)만 쓴다.
// - shots: 찍을 화면의 번호를 쉼표로 이은 것이다("15,18", `--showcase-focus`). null이면 모두
// 찍는다.
//   SkyCarrierValley만 쓴다.
// - clock: 그림을 남기는 실행이 장면을 기다리며 멈춰 둘 게임 시각(초)이다(`--showcase-clock`).
//   SkyCarrierValley만 쓴다.
//
// 오류: 소스 쇼케이스가 아닌 값(IsSourceShowcase)은 InvalidArgument, 할당 실패는 OutOfMemory다.
rocks::Result<rocks::UniquePtr<SourceShowcase>>
CreateSourceShowcase(rocks::Allocator& allocator, SandboxShowcase showcase,
                     rocks::EditorPackageSet& packages, const char* capturePath,
                     rocks::Optional<double> tourStart = {}, const char* shots = nullptr,
                     double clock = 0.0) noexcept;

} // namespace sandbox
