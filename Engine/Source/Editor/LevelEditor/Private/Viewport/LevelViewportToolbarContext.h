#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

class LevelViewportPanel;

// 레벨 viewport 툴바 채우기 문맥 객체다(Docs/Design/RocksStrata 37.12절 6 — UE
// UUnrealEdViewportToolbarContext). 패널이 자기 툴바 채우기 문맥에 더하고, 툴바 동적 묶음이 찾아
// 그 패널의 보기 종류·보기 모드·카메라를 읽고 바꾼다.
//
// 수명: 패널 멤버다(패널의 툴바보다 먼저 선언 — 툴바가 부서진 뒤 부서진다).
struct LevelViewportToolbarContext {
    // 채우기 문맥이 형식을 찾는 이름이다(MenuFillContext::Find).
    static constexpr StringView MenuContextName = "LevelViewportToolbarContext";

    LevelViewportPanel* panel = nullptr;
};

} // namespace rocks::editor
