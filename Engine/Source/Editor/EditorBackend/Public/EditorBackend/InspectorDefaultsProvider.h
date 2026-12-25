#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

// 행의 다름·되돌리기 기준을 원본 대신 정하는 hook이다(Docs/Design/RocksStrata/31-SettingsEditor
// STD132). 기본 Inspector는 대상의 클래스 기본값·노드 기준과 견주고 편집 명령 ResetToDefault로
// 되돌린다(29장 ST6c2). 설정 화면의 대리 객체처럼 기준이 아래 설정 층 값인 원본은 이 hook을 준다 —
// 그러면 다름은 Differs, 되돌리기는 Reset이 정하고 기준 객체 비교·명령은 쓰지 않는다. Show Only
// Modified도 같은 다름을 쓴다.
//
// 사용 예(설정 화면):
//   class SettingsDefaults final : public InspectorDefaultsProvider { ... };
//   (void)view.Initialize({.editors = &editors, .defaults = &settingsDefaults});
class InspectorDefaultsProvider {
public:
    virtual ~InspectorDefaultsProvider() noexcept = default;

    // target의 path 값이 기준과 다른지다(되돌리기 화살표가 보인다). path는 저장 차이 단위 행의
    // 경로다(선택자 없는 필드 단계 — 29장 ST6c2 세부 4).
    virtual bool Differs(ObjectHandle target, const PropertyPath& path) noexcept = 0;

    // targets의 path 값을 기준으로 되돌린다(값은 hook이 바꾸고, Inspector는 뒤에 값을 다시 읽는다).
    // 오류는 hook의 것이고 Inspector는 Warning을 남긴다.
    virtual Result<void> Reset(Span<const ObjectHandle> targets,
                               const PropertyPath& path) noexcept = 0;
};

} // namespace rocks::editor
