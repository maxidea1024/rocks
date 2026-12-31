#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AnimationCurveEditing;

// 커브의 이름을 고르고 검사한다(Docs/Design/AnimationComposition 13.16.9절). UI 스레드 전용이다.

// 새 커브에 권할 이름을 순서대로 out에 더한다: 에셋의 스켈레톤에 등록된 이름과, 같은 스켈레톤의
// 클립과 컴포지션이 쓰는 이름이다. editing에 이미 있는 이름은 뺀다. 스켈레톤을 읽지 못하면
// Warning을 남기고 나머지만 더한다. 오류: 문서를 놓았음 NotReady, 할당 실패.
Result<void> CollectNewCurveNames(EditorPackageSet& packages, const AnimationCurveEditing& editing,
                                  Array<String>& out) noexcept;

// name을 커브의 이름으로 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 Text다. number는 이름을 바꿀 커브의
// 번호이고, 새 커브면 비어 있다. 자기 이름의 대소문자만 바꿀 수 있다.
Text AnimationCurveNameProblem(const AnimationCurveEditing& editing, StringView name,
                               const Optional<uint32>& number) noexcept;

} // namespace rocks::editor
