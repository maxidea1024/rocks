#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <UiCore/VectorImageKey.h>

// 기본 편집 모드(Selection)의 id, 명령, 아이콘이다(Docs/Design/RocksStrata/51-EditorModes.ko.md
// STD331 — UE UEdModeDefault).
namespace rocks::editor {

// 목록의 맨 앞에 늘 있고 EditorMode 객체가 없다.
inline constexpr StringView SelectionModeId = "Selection";
// 명령 id 영역이다("EDMODESX" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다). 다른 모드의
// 명령은 등록하는 모듈의 영역을 쓴다.
inline constexpr uint64 EditorModeCommandDomain = 0x45444D4F44455358ull;
inline constexpr Guid SelectionModeCommand{EditorModeCommandDomain, 1};
inline constexpr ui::VectorImageKey SelectionModeIcon =
    ui::VectorImageKey::FromPath("Viewport/Select");

} // namespace rocks::editor
