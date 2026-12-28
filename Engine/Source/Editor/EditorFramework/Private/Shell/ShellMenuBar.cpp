#include "ShellMenuBar.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>

namespace rocks::editor {

ShellMenuBar::ShellMenuBar(Allocator& allocator, MenuRegistry& registry,
                           const PanelLabelFactory& makeLabel) noexcept
    : allocator_(allocator), registry_(registry), makeLabel_(makeLabel), menuName_(allocator),
      signature_(allocator) {
}

ShellMenuBar::~ShellMenuBar() noexcept {
    if (listening_) {
        registry_.RemoveListener(*this);
    }
}

Result<SharedPtr<ui::Element>> ShellMenuBar::Build(ui::Application& app,
                                                   StringView menuName) noexcept {
    if (host_) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::AlreadyExists);
    }

    if (menuName.IsEmpty()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    auto weak = app.WeakContext();
    if (!weak) {
        return Result<SharedPtr<ui::Element>>::Failure(weak.Error());
    }

    // 메뉴 글자는 셸 factory가 레이블에 묶는다(그 창의 언어 — Docs/Design/Localization 9.2c절).
    const PanelLabelFactory* labels = &makeLabel_;
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator_, allocator_, app,
        ui::MenuLabelFactory::CreateLambda(
            [labels](const Text& text, const ui::FontStyle& font) noexcept {
                return labels->Execute(text, font);
            }));
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<SharedPtr<ui::Element>>::Failure(host.Error());
    }

    // 이름은 막대를 짓기 바로 앞에 정한다(실패하면 아래 한곳에서 비운다).
    context_ = Move(context.Value());
    Result<void> ready = menuName_.TryAssign(menuName);
    Array<BarItem> signature(allocator_);
    SharedPtr<ui::MenuBar> bar;
    if (ready) {
        auto made = MakeBar(signature);
        ready =
            made ? host.Value()->TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
        if (made) {
            bar = Move(made.Value());
        }
    }

    if (ready) {
        ready = bar->RegisterAccelerators();
    }

    if (ready) {
        ready = registry_.AddListener(*this);
    }

    if (!ready) {
        context_.Reset();
        menuName_.Clear();
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    listening_ = true;
    app_ = Move(weak.Value());
    host_ = Move(host.Value());
    bar_ = Move(bar);
    signature_ = Move(signature);
    return Result<SharedPtr<ui::Element>>::Success(host_);
}

Result<void> ShellMenuBar::SetShown(bool shown) noexcept {
    if (!host_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (shown == shown_) {
        return Result<void>::Success();
    }

    if (!shown) {
        // 예약한 다시 짓기도 버린다(다시 보일 때 지금 등록부에서 짓는다).
        rebuild_.Reset();
        (void)host_->RemoveChild(*bar_);
        bar_.Reset();
        signature_.Clear();
        host_->SetVisibility(ui::Visibility::Collapsed);
        shown_ = false;
        return Result<void>::Success();
    }

    if (LiveApplication() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<BarItem> signature(allocator_);
    auto bar = MakeBar(signature);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    // 가속키는 창에 붙은 막대만 단다.
    Result<void> placed = host_->TryAddChild(bar.Value());
    if (placed) {
        placed = bar.Value()->RegisterAccelerators();
    }

    if (!placed) {
        (void)host_->RemoveChild(*bar.Value());
        return placed;
    }

    host_->SetVisibility(ui::Visibility::Visible);
    bar_ = Move(bar.Value());
    signature_ = Move(signature);
    shown_ = true;
    return Result<void>::Success();
}

void ShellMenuBar::OnMenusChanged(MenuRegistry&, uint64) noexcept {
    if (!host_ || rebuild_ || !shown_) {
        return;
    }

    // 최상위 목록이 같으면 할 일이 없다(펼침 메뉴는 열 때마다 등록부에서 채운다 — STD80).
    Array<BarItem> signature(allocator_);
    if (auto collected = CollectSignature(signature); collected) {
        bool same = signature.Size() == signature_.Size();
        for (usize index = 0; same && index < signature.Size(); ++index) {
            same = signature[index].menu.View() == signature_[index].menu.View() &&
                   signature[index].label.IsIdentical(signature_[index].label);
        }

        if (same) {
            return;
        }
    }

    ui::Application* app = LiveApplication();
    if (app == nullptr) {
        return;
    }

    // 막대를 바꾸는 일은 다음 프레임이다(알림은 등록 호출 안 — 막대 메뉴 동작 안일 수도 있다).
    auto timer = app->StartFrameTimer(
        host_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Rebuild(); }));
    if (!timer) {
        Log::Error(LogEditorFramework,
                   "The menu bar '{Menu}' rebuild could not be scheduled ({Error}); the old bar "
                   "stays",
                   menuName_.View(), ErrorCodeName(timer.Error()));
        return;
    }

    rebuild_ = Move(timer.Value());
}

Result<void> ShellMenuBar::CollectSignature(Array<BarItem>& out) noexcept {
    Array<MenuBarItem> items(allocator_);
    if (auto collected = registry_.CollectBarMenus(menuName_.View(), items); !collected) {
        return collected;
    }

    for (const MenuBarItem& item : items) {
        BarItem line{.menu = String(allocator_), .label = item.label.Clone()};
        auto built = line.menu.TryAssign(item.menu);
        if (built) {
            built = out.TryPushBack(Move(line));
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::MenuBar>> ShellMenuBar::MakeBar(Array<BarItem>& signature) noexcept {
    auto bar = SharedPtr<ui::MenuBar>::TryMake(allocator_, allocator_, context_);
    if (!bar) {
        return bar;
    }

    Array<MenuBarItem> items(allocator_);
    auto added = registry_.CollectBarMenus(menuName_.View(), items);
    for (usize index = 0; added && index < items.Size(); ++index) {
        // 막대 메뉴는 열 때마다 등록부에서 채운다(이름은 복사해 쥔다 — 등록부가 바뀌면 items의
        // 문자열은 무효다).
        String name(allocator_);
        added = name.TryAssign(items[index].menu);
        if (!added) {
            break;
        }

        ShellMenuBar* self = this;
        auto fill = ui::MenuFill::TryCreateLambda(
            allocator_, [self, owned = Move(name)](ui::MenuBuilder& menu) noexcept -> Result<void> {
                return self->registry_.Fill(owned.View(), menu, self->fill_);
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
    // 새 막대는 문맥의 Application에 붙는다(창이 먼저 사라졌으면 짓지 않는다).
    if (LiveApplication() == nullptr) {
        return;
    }

    Array<BarItem> signature(allocator_);
    auto bar = MakeBar(signature);
    if (!bar) {
        Log::Error(LogEditorFramework,
                   "The menu bar '{Menu}' could not be rebuilt ({Error}); the old bar stays",
                   menuName_.View(), ErrorCodeName(bar.Error()));
        return;
    }

    // 앞 막대를 먼저 빼서 가속키(창 단위 명령)를 떼고 새 막대가 다시 붙인다(25.5절 6).
    (void)host_->RemoveChild(*bar_);
    bar_ = Move(bar.Value());
    signature_ = Move(signature);
    if (auto added = host_->TryAddChild(bar_); !added) {
        Log::Error(LogEditorFramework,
                   "The rebuilt menu bar '{Menu}' could not be placed ({Error})", menuName_.View(),
                   ErrorCodeName(added.Error()));
        return;
    }

    if (auto registered = bar_->RegisterAccelerators(); !registered) {
        Log::Error(LogEditorFramework,
                   "The rebuilt menu bar '{Menu}' accelerators could not be registered ({Error})",
                   menuName_.View(), ErrorCodeName(registered.Error()));
    }
}

ui::Application* ShellMenuBar::LiveApplication() noexcept {
    if (auto app = app_.Lock(); app && *app) {
        return *app;
    }

    Log::Error(LogEditorFramework,
               "The menu bar '{Menu}' outlived its window; menu changes are ignored (destroy the "
               "bar with its window)",
               menuName_.View());
    return nullptr;
}

} // namespace rocks::editor
