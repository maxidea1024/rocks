#include "ShellMenuBar.h"

#include "ShellMenus.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>

namespace rocks::editor {

namespace {

// 최상위 목록 한 줄에서 하위 메뉴 이름과 글자를 나누는 표지다(이름에는 공백이 없다 — STD74).
constexpr StringView ShellBarSignatureSeparator = "\n";

bool SameShellBarSignature(const Array<String>& left, const Array<String>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].View() != right[index].View()) {
            return false;
        }
    }

    return true;
}

} // namespace

ShellMenuBar::ShellMenuBar(Allocator& allocator, MenuRegistry& registry,
                           const PanelLabelFactory& makeLabel) noexcept
    : allocator_(allocator), registry_(registry), makeLabel_(makeLabel), signature_(allocator) {
}

ShellMenuBar::~ShellMenuBar() noexcept {
    if (listening_) {
        registry_.RemoveListener(*this);
    }
}

Result<SharedPtr<ui::Element>> ShellMenuBar::Build(ui::Application& app) noexcept {
    if (host_) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::AlreadyExists);
    }

    const PanelLabelFactory* labels = &makeLabel_;
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator_, allocator_, app,
        // 셸 레이블 factory는 아직 StringView를 받는다(Docs/Design/Localization 9.2b절 LZ2b3 —
        // LZ2c에서 Text). 등록부 글자는 원문 문맥으로 푼다(번역 catalog는 LZ3).
        ui::MenuLabelFactory::CreateLambda(
            [labels](const Text& text,
                     const ui::FontStyle& font) noexcept -> Result<SharedPtr<ui::TextLabel>> {
                auto resolved = ResolveText(text, TextContextSnapshot::Source());
                if (!resolved) {
                    Log::Error(LogEditorFramework, "Shell menu text could not be resolved: {Error}",
                               ErrorCodeName(resolved.Error()));
                    return Result<SharedPtr<ui::TextLabel>>::Failure(resolved.Error());
                }

                return labels->Execute(resolved.Value().value.View(), font);
            }));
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<SharedPtr<ui::Element>>::Failure(host.Error());
    }

    context_ = Move(context.Value());
    Array<String> signature(allocator_);
    auto bar = MakeBar(signature);
    Result<void> ready =
        bar ? host.Value()->TryAddChild(bar.Value()) : Result<void>::Failure(bar.Error());
    if (ready) {
        ready = bar.Value()->RegisterAccelerators();
    }

    if (ready) {
        ready = registry_.AddListener(*this);
    }

    if (!ready) {
        context_.Reset();
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    listening_ = true;
    app_ = &app;
    host_ = Move(host.Value());
    bar_ = Move(bar.Value());
    signature_ = Move(signature);
    return Result<SharedPtr<ui::Element>>::Success(host_);
}

void ShellMenuBar::OnMenusChanged(MenuRegistry&, uint64) noexcept {
    if (!host_ || rebuild_) {
        return;
    }

    // 최상위 목록이 같으면 할 일이 없다(펼침 메뉴는 열 때마다 등록부에서 채운다 — STD80).
    Array<String> signature(allocator_);
    if (auto collected = CollectSignature(signature);
        collected && SameShellBarSignature(signature, signature_)) {
        return;
    }

    // 막대를 바꾸는 일은 다음 프레임이다(알림은 등록 호출 안 — 막대 메뉴 동작 안일 수도 있다).
    auto timer = app_->StartFrameTimer(
        host_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Rebuild(); }));
    if (!timer) {
        Log::Error(LogEditorFramework,
                   "The main menu bar rebuild could not be scheduled ({Error}); the old bar stays",
                   ErrorCodeName(timer.Error()));
        return;
    }

    rebuild_ = Move(timer.Value());
}

Result<void> ShellMenuBar::CollectSignature(Array<String>& out) noexcept {
    Array<MenuBarItem> items(allocator_);
    if (auto collected = registry_.CollectBarMenus(ShellMainMenuName, items); !collected) {
        return collected;
    }

    for (const MenuBarItem& item : items) {
        auto label = ResolveText(item.label, TextContextSnapshot::Source());
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        String line(allocator_);
        auto built = line.TryAssign(item.menu);
        if (built) {
            built = line.TryAppend(ShellBarSignatureSeparator);
        }

        if (built) {
            built = line.TryAppend(label.Value().value.View());
        }

        if (built) {
            built = out.TryPushBack(Move(line));
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::MenuBar>> ShellMenuBar::MakeBar(Array<String>& signature) noexcept {
    auto bar = SharedPtr<ui::MenuBar>::TryMake(allocator_, allocator_, context_);
    if (!bar) {
        return bar;
    }

    Array<MenuBarItem> items(allocator_);
    auto added = registry_.CollectBarMenus(ShellMainMenuName, items);
    for (usize index = 0; added && index < items.Size(); ++index) {
        // 막대 메뉴는 열 때마다 등록부에서 채운다(이름은 복사해 쥔다 — 등록부가 바뀌면 items의
        // 문자열은 무효다).
        String name(allocator_);
        added = name.TryAssign(items[index].menu);
        if (!added) {
            break;
        }

        MenuRegistry* registry = &registry_;
        auto fill = ui::MenuFill::TryCreateLambda(
            allocator_,
            [registry, owned = Move(name)](ui::MenuBuilder& menu) noexcept -> Result<void> {
                return registry->Fill(owned.View(), menu, MenuFillContext{});
            });
        added = fill ? bar.Value()->AddMenu(items[index].label, Move(fill.Value()))
                     : Result<void>::Failure(fill.Error());
    }

    if (added) {
        added = CollectSignature(signature);
    }

    if (!added) {
        return Result<SharedPtr<ui::MenuBar>>::Failure(added.Error());
    }

    return bar;
}

void ShellMenuBar::Rebuild() noexcept {
    // 예약은 한 번이다(콜백 안에서 놓아도 된다 — UiTimer 계약).
    rebuild_.Reset();
    Array<String> signature(allocator_);
    auto bar = MakeBar(signature);
    if (!bar) {
        Log::Error(LogEditorFramework,
                   "The main menu bar could not be rebuilt ({Error}); the old bar stays",
                   ErrorCodeName(bar.Error()));
        return;
    }

    // 앞 막대를 먼저 빼서 가속키(창 단위 명령)를 떼고 새 막대가 다시 붙인다(25.5절 6).
    (void)host_->RemoveChild(*bar_);
    bar_ = Move(bar.Value());
    signature_ = Move(signature);
    if (auto added = host_->TryAddChild(bar_); !added) {
        Log::Error(LogEditorFramework, "The rebuilt main menu bar could not be placed ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    if (auto registered = bar_->RegisterAccelerators(); !registered) {
        Log::Error(LogEditorFramework,
                   "The rebuilt main menu bar accelerators could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
    }
}

} // namespace rocks::editor
