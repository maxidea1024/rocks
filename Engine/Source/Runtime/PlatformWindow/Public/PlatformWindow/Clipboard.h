#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::platform {

// 현재 데스크톱 세션의 텍스트 클립보드와 UTF-8을 주고받는다. 윈도우 이벤트 스레드에서 호출한다.
// 읽기에 실패하면 output을 유지한다. 백엔드가 없는 플랫폼은 Unsupported를 반환한다.
ROCKS_PLATFORMWINDOW_API Result<void> ReadClipboardText(String& output) noexcept;
ROCKS_PLATFORMWINDOW_API Result<void> WriteClipboardText(StringView text) noexcept;

// 클립보드에 그림이 있는지다. 내용을 읽지 않으므로 메뉴를 열 때마다 물어도 된다.
ROCKS_PLATFORMWINDOW_API bool HasClipboardImage() noexcept;

// 클립보드의 그림을 그림 파일 하나의 내용으로 준다. PNG가 있으면 PNG고, 없으면 PNG나 BMP로 바꾼
// 것이다. 화면 캡처 도구와 브라우저가 넣은 그림을 받는다. 파일을 복사한 것은 그림이 아니다. 윈도우
// 이벤트 스레드에서 호출한다.
//
// 사용 예:
//   Array<uint8> file(allocator);
//   if (platform::HasClipboardImage() && platform::ReadClipboardImage(file)) {
//       image::DecodeImage(allocator, file.View(), image::ImageFileFormat::Unknown, {}, decoded);
//   }
//
// 오류: 그림이 없으면 NotFound, 다른 프로그램이 클립보드를 쓰고 있으면 Busy, 내용이 깨졌으면
// CorruptData, 할당 실패, 백엔드가 없으면 Unsupported. 실패하면 file은 정해지지 않는다.
ROCKS_PLATFORMWINDOW_API Result<void> ReadClipboardImage(Array<uint8>& file) noexcept;

} // namespace rocks::platform
