#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 바꾼 이름이 숫자로 시작하면 앞에 붙이는 말이다.
inline constexpr StringView LevelScriptPathPrefix = "Level";
inline constexpr StringView LevelScriptFieldPrefix = "Actor";

// 레벨 스크립트의 파일·클래스·필드 이름을 짓는 계산이다(Docs/Design/LevelScript 4.8절 "생성 경로").
// 결과는 Sparks 경로 구간 규칙(SparksLanguage 3.4절 — 영문 대문자로 시작하는 ASCII 영문자·숫자)을
// 지키고 Windows 예약 이름(Con, Aux 등)이 아니다. 화면과 파일을 모른다. 어느 스레드에서나 부른다.
struct LevelScriptNameDraft {
    explicit LevelScriptNameDraft(Allocator& allocator) noexcept : text(allocator) {
    }

    String text;
    // 옮길 수 없는 글자(한글 등)를 버렸거나 남은 글자가 없어 접두로 채웠다. text를 초안으로 두고
    // 사용자에게 이름을 묻는다.
    bool needsReview = false;
};

// source를 이름 하나로 바꾼다. 영문자·숫자가 아닌 ASCII에서 나누고 조각마다 첫 글자를 대문자로 해
// 잇는다. 숫자로 시작하면 prefix를 앞에 붙인다. prefix는 그 자체로 바른 이름이어야 한다. 오류: 할당
// 실패 OutOfMemory(out은 그대로다).
//
// 사용 예:
//   LevelScriptNameDraft name(allocator);
//   (void)MakeLevelScriptName("forest-night", LevelScriptPathPrefix, name);   // ForestNight
Result<void> MakeLevelScriptName(StringView source, StringView prefix,
                                 LevelScriptNameDraft& out) noexcept;

// 콘텐츠 루트 기준 레벨 경로(폴더와 이름, 확장자 없음, 구분자 '/')를 구간마다 바꾼다. 빈 구간은
// 건너뛴다. 오류는 MakeLevelScriptName과 같다.
//
// 사용 예:
//   (void)MakeLevelScriptPath("stages/01_intro", path);   // Stages/Level01Intro
Result<void> MakeLevelScriptPath(StringView levelPath, LevelScriptNameDraft& out) noexcept;

// 이름이 이미 쓰이는지다. 대소문자 무시는 답하는 쪽이 한다.
using LevelScriptNameQuery = Delegate<bool(StringView)>;

// 쓰이지 않는 이름을 고른다. name이 비어 있으면 그대로, 쓰이면 2부터 가장 작은 번호를 붙인다.
// name이 숫자로 끝나면 사이에 V를 넣는다(Forest2, Stage01V2). name은 바른 이름이어야 한다. 오류:
// 묶이지 않은 taken InvalidArgument, 번호가 모두 쓰임 CapacityExceeded, 할당 실패 OutOfMemory(out은
// 그대로다).
Result<void> PickLevelScriptName(StringView name, const LevelScriptNameQuery& taken,
                                 String& out) noexcept;

} // namespace rocks::editor
