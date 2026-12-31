#pragma once

#include <EditorBackend/WorldEditing/ComponentActions.h>

namespace rocks::ui {

struct KeyChord;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;

// 컴포넌트 트리가 편집에 쓰는 곳이다(Docs/Design/RocksStrata 47.6절). InspectorPanel이 구현한다.
// 트리보다 오래 산다. UI 스레드 전용이다.
class ComponentTreeHost {
public:
    virtual ~ComponentTreeHost() = default;

    // 열린 레벨의 편집 대상이다. 레벨이 없으면 IsValid가 거짓이다.
    virtual ComponentEditTarget EditTarget() noexcept = 0;
    // 컴포넌트를 바꿀 수 있는지다(레벨이 열렸고 Tryout 중이 아니다).
    virtual bool CanEdit() const noexcept = 0;
    // components를 같은 Actor 안에 복제하고 사본을 고른다(Docs/Design/RocksStrata 62.6절). 하나면
    // 이름 편집을 열고, 여럿이면 첫 사본을 보인다. 실패하면 알림을 띄운다. components는 부르는
    // 동안만 유효하면 된다.
    virtual void DuplicateComponents(Span<const ObjectHandle> components) noexcept = 0;
    // 셸 명령 등록부다(null이면 Duplicate·Delete·Rename 키와 메뉴 단축키 표시가 없다).
    virtual const EditorCommands* ShellCommands() const noexcept = 0;
    // 레벨 viewport를 object(Actor나 컴포넌트)에 맞춘다(두 번 누르기).
    virtual void FrameObject(ObjectHandle object) noexcept = 0;
    // 트리가 받지 않은 키를 레벨 viewport로 보낸다(받았으면 참).
    virtual bool ProcessLevelKey(const ui::KeyChord& chord, bool repeat) noexcept = 0;
};

} // namespace rocks::editor
