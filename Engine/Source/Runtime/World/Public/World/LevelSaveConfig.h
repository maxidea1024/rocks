#pragma once

#include <Base/Types.h>

namespace rocks {

// 레벨 본문을 저장하는 구성이다(Docs/Design/LevelPackage/06-World.ko.md 6.2절 — 에셋 몫의 본문
// 인코딩·해석이 같은 enum을 쓴다). Editor는 편집기 저장(EditorOnly 필드·클래스 포함, Editor 기본값
// 대비 차이), Cooked는 쿠킹(EditorOnly 필드를 쓰지 않고 Cooked 기본값 대비 차이 — EditorOnly 클래스
// 객체는 그 전에 StripEditorOnlyLevelObjects가 임시 Registry에서 뺀다)이다.
enum class LevelSaveConfig : uint8 {
    Editor,
    Cooked
};

} // namespace rocks
