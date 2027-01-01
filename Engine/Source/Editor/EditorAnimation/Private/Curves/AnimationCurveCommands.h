#pragma once

#include "AnimationCurveWorkspace.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Dialogs/EditorQuestion.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

// 커브에 하는 일과 그 메뉴다(Docs/Design/AnimationComposition 13.16.9절). 어느 것이든 실행 취소 한
// 단계이고, 할 수 없으면 아무것도 바꾸지 않는다. 컴포지션과 클립의 편집기가 함께 쓴다. 메뉴를 여는
// 것은 편집기의 일이다.
//
// 인자의 number는 AnimationCurveEditing의 번호다. 없어진 번호면 아무 일도 하지 않는다. 잃는 것이
// 있는 명령은 먼저 묻고, 물음은 한 번에 하나다. 메뉴 항목이 창보다 오래 남을 수 있어 약하게
// 가리킨다. UI 스레드 전용이다.
//
// 사용 예:
//   auto curves = SharedPtr<AnimationCurveCommands>::TryMake(allocator, allocator);
//   (void)curves.Value()->Start({.editing = &editing, .tracks = &tracks, ...});
//   curves.Value()->Add("Speed", false);
//   curves.Value()->Release();   // editing과 트랙을 놓기 전에
class AnimationCurveCommands final : public EnableSharedFromThis<AnimationCurveCommands> {
public:
    explicit AnimationCurveCommands(Allocator& allocator) noexcept;
    ~AnimationCurveCommands() noexcept;

    AnimationCurveCommands(const AnimationCurveCommands&) = delete;
    AnimationCurveCommands& operator=(const AnimationCurveCommands&) = delete;

    // 커브 줄에 메뉴를 단다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(AnimationCurveWorkspace&& workspace) noexcept;
    // 물음을 닫는다. 그 뒤에는 모든 명령이 꺼지고 메뉴가 비어 있다. onNotice 안에서 불러도 된다.
    void Release() noexcept;

    // 끝에 더하고 그 줄을 보인다. 메타데이터는 값이 1인 키 하나를 갖는다. 쓸 수 없는 이름이면
    // 알린다.
    void Add(StringView name, bool isMetadata) noexcept;
    // Curve Editor에서 연다. 메타데이터면 아무 일도 하지 않는다.
    void Edit(uint32 number) noexcept;
    // 메타데이터로 바꾸면 키를 버린다. 키가 둘 이상이면 먼저 묻는다.
    void SetMetadata(uint32 number, bool isMetadata) noexcept;
    // 시간을 늘이는 데 쓰는 커브면 먼저 묻는다.
    void Remove(uint32 number) noexcept;
    // 먼저 묻는다.
    void RemoveAll() noexcept;

    // 줄의 메뉴다. 머리 줄이면 curve가 비어 있다.
    void FillMenu(ui::MenuBuilder& menu, const Optional<uint32>& curve) noexcept;

private:
    using Confirmed = void (AnimationCurveCommands::*)(uint32) noexcept;

    // 다시 읽는다. 놓았으면 거짓이다.
    bool Refresh() const noexcept;
    bool CanEdit() const noexcept;
    // 고칠 수 있을 때 번호의 커브가 있는 자리다.
    Optional<uint32> Find(uint32 number) const noexcept;
    void Notify(const Text& reason) const noexcept;
    // Yes면 action을 number로 부른다.
    void Ask(Text&& message, Confirmed action, uint32 number) noexcept;

    void ConvertNow(uint32 number, bool isMetadata) noexcept;
    void ToMetadataNow(uint32 number) noexcept;
    void RemoveNow(uint32 number) noexcept;
    void RemoveAllNow(uint32 number) noexcept;

    void FillHeaderMenu(ui::MenuBuilder& menu) noexcept;
    void FillCurveMenu(ui::MenuBuilder& menu, uint32 number) noexcept;
    void AddNameMenu(ui::MenuBuilder& menu, bool isMetadata) noexcept;

    Allocator& allocator_;
    AnimationCurveWorkspace workspace_{};
    EditorQuestion question_;
};

} // namespace rocks::editor
