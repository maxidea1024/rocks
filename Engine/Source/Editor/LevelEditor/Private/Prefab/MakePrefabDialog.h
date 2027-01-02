#pragma once

#include "MakePrefabOptions.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class CheckBox;
class ComboButton;
class CustomDialog;
class Element;
class Grid;
class TextComboBox;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorWorldSource;

// 고른 Actor로 prefab을 만들기 전에 기준점을 묻는 창이다(Docs/Design/Prefab/
// 42-Pf10gMakePrefab.ko.md — UE SNewLevelInstanceDialog): Pivot Type, Pivot Actor, OK와 Cancel, 그
// 아래 "Always show dialog". Pivot Actor는 종류가 Actor일 때만 고를 수 있고, 비어 있으면 OK가
// 꺼진다. 한 번만 연다. 놓으면 답 없이 닫는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto dialog = UniquePtr<MakePrefabDialog>::TryMake(allocator, allocator);
//   auto shown = dialog.Value()->Show({.from = anchor, .source = source, .types = types,
//                                      .shaper = shaper, .options = options, .reply = reply});
class MakePrefabDialog final {
public:
    // 닫힐 때 한 번 부른다. confirmed가 거짓이면 취소다. 이 안에서 창을 놓아도 된다.
    using Reply = Delegate<void(bool confirmed, const MakePrefabOptions& options)>;

    struct Args {
        // 이것이 붙은 창 위에 모달로 뜬다.
        const ui::Element& from;
        // Pivot Actor의 목록을 여기서 읽는다.
        EditorWorldSource& source;
        // 목록의 아이콘을 정한다. null이면 모두 Actor 아이콘이다.
        TypeRegistry* types = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 처음 값이다.
        MakePrefabOptions options{};
        Reply reply{};
    };

    explicit MakePrefabDialog(Allocator& allocator) noexcept;
    ~MakePrefabDialog() noexcept;

    MakePrefabDialog(const MakePrefabDialog&) = delete;
    MakePrefabDialog& operator=(const MakePrefabDialog&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 창을 만들거나 열지 못함(reply는
    // 불리지 않는다).
    Result<void> Show(Args&& args) noexcept;

    // Pivot Actor를 바꾼다. 목록에서 고른 것과 같다.
    void PickPivotActor(ObjectHandle actor) noexcept;

    // 시험이 보는 부품이다(열기 전 null).
    ui::CustomDialog* Dialog() const noexcept;
    ui::TextComboBox* PivotBox() const noexcept;
    ui::ComboButton* ActorButton() const noexcept;
    ui::CheckBox* AlwaysShowBox() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeContent(const Args& args) noexcept;
    Result<void> MakePivotRows(const Args& args, ui::Grid& grid) noexcept;
    Result<SharedPtr<ui::Element>> MakeActorMenu() noexcept;
    void HandlePivotChanged(int32 index) noexcept;
    void HandleClosed(int32 button) noexcept;
    // 지금 값에 맞게 Pivot Actor의 글과 켜짐, OK 단추를 맞춘다.
    void Refresh() noexcept;

    Allocator& allocator_;
    EditorWorldSource* source_ = nullptr;
    TypeRegistry* types_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::TextComboBox> pivot_;
    SharedPtr<ui::ComboButton> actor_;
    SharedPtr<ui::TextLabel> actorName_;
    SharedPtr<ui::CheckBox> alwaysShow_;
    MakePrefabOptions options_;
    Reply reply_;
};

} // namespace rocks::editor
