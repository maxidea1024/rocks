#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 레벨 스크립트에 넣을 액터 필드 하나다.
struct LevelScriptReference {
    StringView name;
    StringView type;
    // 타입이 Sparks 클래스면 그 모듈이다(`<패키지>/<모듈 경로>`, 예: "Game/Props/Door"). C++
    // 클래스면 비운다.
    StringView module;
};

// 레벨 스크립트에 넣을 handler 하나다.
struct LevelScriptEvent {
    StringView field;
    StringView event;
    // 필드가 아직 없으면 함께 넣을 필드다. name은 field와 같아야 한다. 있으면 null이다.
    const LevelScriptReference* reference = nullptr;
};

// VS Code의 Sparks 확장에 편집을 맡기는 URI를 짓는다(Docs/Design/LevelScript 4.8절 "언어 서버
// 채널"). 확장이 언어 서버에 물어 편집하고 저장한다. 답은 돌아오지 않으므로 부르는 쪽은 컴파일된
// 클래스에서 필드를 찾는다. file은 `.spark` 파일의 절대 경로다(구분자는 '/'나 '\'). 오류: 빈 값이나
// 절대 경로가 아닌 file InvalidArgument, field와 reference의 이름이 다름 InvalidArgument, 잘못된
// UTF-8 InvalidArgument, 할당 실패 OutOfMemory(out은 그대로다).
//
// 사용 예:
//   (void)MakeAddReferenceUri("C:/Game/Scripts/Levels/Stage01.spark", "Stage01",
//                             {.name = "Gate", .type = "Actor", .module = {}}, uri);
Result<void> MakeAddReferenceUri(StringView file, StringView className,
                                 const LevelScriptReference& reference, String& out) noexcept;
Result<void> MakeAddEventUri(StringView file, StringView className, const LevelScriptEvent& event,
                             String& out) noexcept;

} // namespace rocks::editor
