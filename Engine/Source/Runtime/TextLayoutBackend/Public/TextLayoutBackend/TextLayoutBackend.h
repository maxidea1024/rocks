#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <TextLayout/TextBackend.h>

// FreeType·HarfBuzz·ICU·msdfgen 글꼴 backend다(Docs/Design/Font 6.8절, ClientOnly). 전역 등록 표는
// 없다 — 호스트가 InitializeTextLibraries로 프로세스 전역 라이브러리 상태를 한 번 준비하고,
// CreateTextBackend로 만든 backend를 TextLayout 사용자(UI·도구·시험)에게 넘긴다.
//
// 사용 예:
//   if (auto ready = text::InitializeTextLibraries(icuData); !ready) { return ready.Error(); }
//   auto backend = text::CreateTextBackend({.allocator = &allocator});
//   auto face = backend.Value()->OpenFace({.data = faceData});
namespace rocks::text {

// 프로세스 전역 라이브러리 상태를 한 번 준비한다: ICU 할당 hook(u_setMemoryFunctions)과 데이터
// 패키지(udata_setCommonData). 첫 ICU·HarfBuzz 사용보다 먼저 불러야 한다. icuData는 IcuData
// 부분집합(icudt79l.dat) byte다. 복사해서 프로세스 끝까지 두므로 부르는 동안만 살아 있으면 된다.
//
// 다시 부르면 내용을 비교한다. 같으면 성공이고(버퍼가 달라도 된다), 다르면 InvalidArgument이며 처음
// 자료를 계속 쓴다. 빈 자료, 읽을 수 없는 자료, 링크한 ICU와 판이 다른 자료도 InvalidArgument다.
// 복사하지 못하면 OutOfMemory이고 다시 부를 수 있다. 스레드 안전하다.
ROCKS_TEXTLAYOUTBACKEND_API Result<void>
InitializeTextLibraries(Span<const uint8> icuData) noexcept;

struct TextBackendOptions {
    // backend·face·FreeType 할당에 쓴다. backend보다 오래 살아야 한다.
    Allocator* allocator = nullptr;
};

// backend를 만든다. allocator가 없으면 InvalidArgument, InitializeTextLibraries 전이면 NotReady,
// FreeType library 생성 실패는 OutOfMemory다. backend와 그 face는 한 스레드에서 쓴다(6.7절).
ROCKS_TEXTLAYOUTBACKEND_API Result<UniquePtr<TextBackend>>
CreateTextBackend(const TextBackendOptions& options) noexcept;

} // namespace rocks::text
