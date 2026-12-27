#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 새 레벨 스크립트의 기반 클래스다(프로젝트 설정 DefaultLevelScriptClass). 엔진과 게임의 C++
// 클래스는 Rocks 패키지에 있어 import 없이 보인다. 그때는 packageName과 modulePath가 비어 있다.
struct LevelScriptBase {
    // 원문에 쓰는 클래스 이름이다(예: "LevelScript").
    StringView className;
    // Sparks 클래스면 그 패키지 이름과 패키지 안 import 경로다(예: "Combat", "Stages.StageBase").
    StringView packageName;
    StringView modulePath;
    // Sparks에서 상속할 수 있는지다. Sparks 클래스는 `open class`면 참이다. C++ 클래스는 Sparks에
    // 노출되고 상속을 막지 않았으며(NotScriptExtensible) 구현하지 않은 추상 함수가 없으면 참이다.
    // 그렇지 않은 기반으로 만든 파일은 컴파일되지 않는다.
    bool canDerive = false;
};

// 새 파일이 들어갈 자리다.
struct LevelScriptTarget {
    StringView className;
    StringView packageName;
    // 패키지의 profile이 full인지다. core에서는 Sparks 클래스를 상속하지 못한다(SparksLanguage
    // SD27).
    bool fullProfile = false;
    // 패키지 manifest의 dependencies다.
    Span<const StringView> dependencies;
};

// 기반을 쓸 수 없는 까닭이다.
enum class LevelScriptBaseProblem : uint8 {
    None,
    CorePackage,
    NotOpen,
    NotExtensible,
    NotDependency,
};

// target에서 base를 상속할 수 있는지 본다. 파일을 만들기 전에 부르고, None이 아니면
// LevelScriptBaseProblemText를 보이고 멈춘다.
LevelScriptBaseProblem CheckLevelScriptBase(const LevelScriptTarget& target,
                                            const LevelScriptBase& base) noexcept;

// 사용자에게 보일 까닭이다. None이면 빈 글이다.
Text LevelScriptBaseProblemText(LevelScriptBaseProblem problem, const LevelScriptTarget& target,
                                const LevelScriptBase& base) noexcept;

// 새 레벨 스크립트 파일의 내용을 짓는다(Docs/Design/LevelScript 4.8절 "템플릿"). 줄 끝은 LF다.
// 이름이 바른지는 보지 않는다. LevelScriptNames가 지은 이름을 넘긴다. 어느 스레드에서나 부른다.
// 오류: 클래스 이름이 비었거나 둘이 같음 InvalidArgument, 쓸 수 없는 기반 InvalidArgument, 할당
// 실패 OutOfMemory(out은 그대로다).
//
// 사용 예:
//   const LevelScriptTarget target{.className = "Stage01", .packageName = "Game", ...};
//   (void)MakeLevelScriptSource(target, {.className = "LevelScript", ...}, text);
Result<void> MakeLevelScriptSource(const LevelScriptTarget& target, const LevelScriptBase& base,
                                   String& out) noexcept;

} // namespace rocks::editor
