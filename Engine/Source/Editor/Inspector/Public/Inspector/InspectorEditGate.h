#pragma once

#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

// 행 하나의 편집 상태다(InspectorEditGate::EditState). readOnly면 행 값 칸·붙여넣기·되돌리기가
// 꺼진다. allowsReset이면 그래도 기본값으로 되돌릴 수는 있다(새로 고치지는 못하지만 전에 저장된
// 값은 지울 수 있는 자리). note는 행 툴팁 끝에 붙는 한 줄이다(빈 Text면 없음 — 예: "Not a user
// setting").
struct InspectorEditState {
    bool readOnly = false;
    bool allowsReset = false;
    Text note{};
};

// 행마다 편집 가능 여부와 툴팁 안내를 원본 대신 정하는 hook이다(Docs/Design/RocksStrata/
// 31-SettingsEditor 31.4절 세부 14 c1). 기본 Inspector는 필드 메타(ReadOnly·DisplayOnly)와 편집
// 명령 유무로만 정한다. 설정 화면처럼 같은 struct 안에서 멤버마다 쓸 수 있는지가 다른 원본은 이
// hook을 준다 — 원본이 값을 읽을 때마다(문서 revision마다) 필드 행(경로 단계 둘 이상)에 대상마다
// 부른다. 한 대상이라도 readOnly면 행이 읽기 전용이고, note는 첫 대상의 것을 쓴다.
//
// 사용 예(설정 화면):
//   class SettingsGate final : public InspectorEditGate { ... };
//   (void)view.Initialize({.editors = &editors, .editGate = &gate});
//
// 수명: 보기보다 오래 산다. note는 Inspector가 바로 복사한다(다음 호출까지만 유효해도 된다).
class InspectorEditGate {
public:
    virtual ~InspectorEditGate() noexcept = default;

    // target의 path 행 상태다. path는 대상 기준 필드 경로다(첫 단계가 맨 위 필드).
    virtual InspectorEditState EditState(ObjectHandle target,
                                         const PropertyPath& path) noexcept = 0;
};

} // namespace rocks::editor
