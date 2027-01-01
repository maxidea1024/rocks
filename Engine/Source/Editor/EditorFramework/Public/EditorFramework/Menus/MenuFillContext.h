#pragma once

#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

// 문맥 하나에 넣을 수 있는 문맥 객체 수다(패널 하나 + 선택 같은 몇 개면 넉넉하다).
inline constexpr usize MenuContextCapacity = 4;
// 문맥 하나에 넣을 수 있는 명령 목록 수다(주 메뉴 막대가 MainFrame·Generic·요소 트리 셋을 쓴다 —
// 26장 STD89).
inline constexpr usize MenuCommandListCapacity = 4;

// 채우기 문맥이다(Docs/Design/RocksStrata 25장 STD79 — UE FToolMenuContext). 명령 항목이 찾을
// 명령 목록들(넣은 순서로 찾는다 — UE AppendCommandList, 26장 STD89)과, 동적 묶음·동작이 찾을 형식
// 있는 문맥 객체를 나른다. 문맥 객체 형식 T는 `static constexpr StringView MenuContextName`을
// 둔다(형식 표지 — 템플릿 정적 주소는 DLL마다 달라 모듈 사이에서 같은 형식을 알아보지 못한다).
// 값으로 복사된다(하위 메뉴가 열 때 쓴다) — 가리키는 명령 목록·객체는 그 메뉴가 닫힐 때까지 살아야
// 한다.
//
// 사용 예(Outliner 문맥 메뉴):
//   MenuFillContext context;
//   (void)context.AddCommands(*commands_);
//   (void)context.Add(*this);                    // OutlinerView::MenuContextName = "OutlinerView"
//   registry.Fill("LevelEditor.Outliner.ContextMenu", menu, context);
//   // 동적 묶음: if (OutlinerView* view = context.Find<OutlinerView>()) { ... }
class MenuFillContext {
public:
    // 명령 항목이 찾을 명령 목록을 더한다. 같은 목록이 이미 있으면 AlreadyExists, 가득 차면
    // CapacityExceeded다.
    Result<void> AddCommands(const ui::CommandList& commands) noexcept {
        for (usize index = 0; index < commandCount_; ++index) {
            if (commands_[index] == &commands) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        if (commandCount_ == MenuCommandListCapacity) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        commands_[commandCount_] = &commands;
        ++commandCount_;
        return Result<void>::Success();
    }

    // 더한 명령 목록을 뺀다. 남은 목록의 차례는 그대로다. 없는 목록이면 아무 일도 없다. 이미 열린
    // 하위 메뉴는 복사한 문맥으로 목록을 계속 가리키므로, 목록을 놓을 때는 그 메뉴를 먼저 닫는다.
    //
    // 사용 예(창 내용을 바꿔 끼울 때):
    //   context.RemoveCommands(*oldCommands);
    //   (void)context.AddCommands(*newCommands);
    void RemoveCommands(const ui::CommandList& commands) noexcept {
        usize kept = 0;
        for (usize index = 0; index < commandCount_; ++index) {
            if (commands_[index] != &commands) {
                commands_[kept] = commands_[index];
                ++kept;
            }
        }

        for (usize index = kept; index < commandCount_; ++index) {
            commands_[index] = nullptr;
        }

        commandCount_ = kept;
    }

    // id 명령 동작이 매핑된 첫 목록이다(UE FToolMenuContext::GetActionForCommand). 매핑된 목록이
    // 없으면 정의가 있는 첫 목록(항목은 꺼진 채 보인다), 정의도 없으면 null이다(명령 항목은 Warning
    // 뒤 빠진다).
    const ui::CommandList* FindCommands(Guid id) const noexcept {
        const ui::CommandList* defined = nullptr;
        for (usize index = 0; index < commandCount_; ++index) {
            const ui::CommandList* list = commands_[index];
            if (list->Definitions().Find(id) == nullptr) {
                continue;
            }

            if (list->IsMapped(id)) {
                return list;
            }

            if (defined == nullptr) {
                defined = list;
            }
        }

        return defined;
    }

    usize CommandListCount() const noexcept {
        return commandCount_;
    }

    // 문맥 객체를 더한다. 같은 형식이 이미 있으면 AlreadyExists, 가득 차면 CapacityExceeded다.
    template <class T>
    Result<void> Add(T& object) noexcept {
        if (Find<T>() != nullptr) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (count_ == MenuContextCapacity) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        items_[count_] = Item{T::MenuContextName, &object};
        ++count_;
        return Result<void>::Success();
    }

    // 형식 T의 문맥 객체다(없으면 null).
    template <class T>
    T* Find() const noexcept {
        for (usize index = 0; index < count_; ++index) {
            if (items_[index].name == T::MenuContextName) {
                return static_cast<T*>(items_[index].object);
            }
        }

        return nullptr;
    }

    usize Count() const noexcept {
        return count_;
    }

private:
    struct Item {
        StringView name{};
        void* object = nullptr;
    };

    Item items_[MenuContextCapacity]{};
    usize count_ = 0;
    const ui::CommandList* commands_[MenuCommandListCapacity]{};
    usize commandCount_ = 0;
};

} // namespace rocks::editor
