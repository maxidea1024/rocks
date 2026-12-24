#pragma once

#include "SandboxShowcase.h"
#include "SourceShowcase.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <World/World.h>

namespace sandbox {

class SandboxEditorSource;

// showcase의 맵을 만든다. SandboxSource 모듈에만 있다.
//
// - source: 시작한 에디터 에셋 소스다. 돌려준 객체보다 오래 산다.
// - capturePath: 화면을 남기는 실행의 PNG 경로다(`--capture`). null이 아니면 맵이 판정까지 하고
//   스스로 끝낸다. 맵이 그림을 더 남기면 이 이름 뒤에 말을 붙인다. 돌려준 객체보다 오래 산다.
//
// 오류: 소스 쇼케이스가 아닌 값(IsSourceShowcase)과 시작하지 않은 source는 InvalidArgument, 할당
// 실패는 OutOfMemory다.
rocks::Result<rocks::UniquePtr<SourceShowcase>>
CreateSourceShowcase(rocks::Allocator& allocator, SandboxShowcase showcase,
                     SandboxEditorSource& source, const char* capturePath) noexcept;

// 소스 쇼케이스의 World가 더 쓰는 하위 시스템(지형 색인 — Docs/Design/Terrain 2.7절)이다.
// SandboxSource 모듈에만 있다.
rocks::WorldSubsystemType SourceShowcaseWorldSubsystem() noexcept;

} // namespace sandbox
