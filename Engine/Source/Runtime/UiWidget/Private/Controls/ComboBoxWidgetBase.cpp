#include <Core/ScopeExit.h>
#include <UiWidget/Controls/ComboBoxWidgetBase.generated.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Text/WidgetFontSize.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

ComboBoxWidgetBase::ComboBoxWidgetBase(Allocator& allocator) noexcept
    : opening_(allocator), selectionChanged_(allocator) {
}

ComboBoxWidgetBase::~ComboBoxWidgetBase() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<ComboBox>(*live).DisconnectModel();
    }
}

int32 ComboBoxWidgetBase::SelectedIndex() const noexcept {
    return selectedIndex_;
}

bool ComboBoxWidgetBase::CanEditOptions() const noexcept {
    return !generating_;
}

int32 ComboBoxWidgetBase::SelectionAfterRemoving(usize index) const noexcept {
    if (selectedIndex_ < 0 || static_cast<usize>(selectedIndex_) < index) {
        return selectedIndex_;
    }

    return index == static_cast<usize>(selectedIndex_) ? -1 : selectedIndex_ - 1;
}

void ComboBoxWidgetBase::OptionsChanged(int32 selection) noexcept {
    const bool changed = selectedIndex_ != selection;
    selectedIndex_ = selection;
    // 선택 항목이 지워져 해제되면 Element가 (-1, Direct) 사건을 보낸다(UE RemoveOption →
    // ClearSelection — 위젯이 있을 때만, 21.5a절).
    auto live = CachedElement();
    if (live) {
        StaticElementCast<ComboBox>(*live).UpdateOptions(OptionCount(), selection);
    }

    // 위젯이 있고 선택이 해제되면 Element 사건 처리가 알린다(두 번 알리지 않는다).
    if (changed && !(live && selection < 0)) {
        LogNotifyFailure(NotifyChanged<&ComboBoxWidgetBase::selectedIndex_>(), "selectedIndex");
    }
}

Result<void> ComboBoxWidgetBase::SetSelectedIndex(ObjectRegistry& objects, int32 index) noexcept {
    if (index < -1 || (index >= 0 && static_cast<usize>(index) >= OptionCount())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (generating_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // Element가 있으면 그 선택 경로가 값·필드 통지·사건을 맡는다(까닭 Direct).
    if (auto live = CachedElement()) {
        return StaticElementCast<ComboBox>(*live).Select(index, SelectionCause::Direct);
    }

    if (index == selectedIndex_) {
        return Result<void>::Success();
    }

    selectedIndex_ = index;
    LogNotifyFailure(NotifyChanged<&ComboBoxWidgetBase::selectedIndex_>(), "selectedIndex");
    // UE SetSelectedIndex는 위젯이 없으면 HandleSelectionChanged(Direct)로 사건을 보낸다
    // (ComboBoxString.cpp 226–247행). 해제(-1)는 ClearSelection처럼 사건이 없다.
    if (index >= 0) {
        selectionChanged_.Broadcast({objects, objects.OwnerAccess(), Handle()}, index,
                                    WidgetSelectionCause::Direct);
    }

    return Result<void>::Success();
}

Event<int32, WidgetSelectionCause>& ComboBoxWidgetBase::OnSelectionChanged() noexcept {
    return selectionChanged_;
}

void ComboBoxWidgetBase::SetOptionFactory(ComboBox::MakeOption&& factory) noexcept {
    factory_ = Move(factory);
}

Result<SharedPtr<Element>> ComboBoxWidgetBase::MakeOption(ObjectRegistry& objects, usize index,
                                                          bool display) noexcept {
    if (generating_ || index >= OptionCount()) {
        return Result<SharedPtr<Element>>::Failure(generating_ ? ErrorCode::Busy
                                                               : ErrorCode::InvalidArgument);
    }

    generating_ = true;
    ROCKS_ON_SCOPE_EXIT {
        generating_ = false;
    };
    if (factory_) {
        return factory_.Execute(index, display);
    }

    auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<SharedPtr<Element>>::Failure(outer.Error());
    }

    auto tree = objects.Resolve<WidgetTree>(access, outer.Value());
    if (!tree || !tree.Value().Get().Value()->FindTextShaper(objects)) {
        return Result<SharedPtr<Element>>::Failure(tree ? ErrorCode::NotReady : tree.Error());
    }

    auto& allocator = objects.ObjectAllocator();
    String string(allocator);
    auto name = WriteLabel(objects, index, string);
    if (!name) {
        return Result<SharedPtr<Element>>::Failure(name.Error());
    }

    // 항목 이름은 값이지만 묶는다 — 콤보 상자·목록 안(트리 안)이라 글꼴 언어가 바뀌면 스스로 다시
    // 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4). Text 할당 실패는 InvalidArgument로 온다.
    auto label = MakePlainLabel(allocator, tree.Value().Get().Value()->FindTextShaper(objects),
                                Text::FromValue(string.View()), DefaultWidgetFontSize);
    return label ? Result<SharedPtr<Element>>::Success(Move(label.Value()))
                 : Result<SharedPtr<Element>>::Failure(label.Error());
}

Result<SharedPtr<Element>> ComboBoxWidgetBase::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    auto combo = SharedPtr<ComboBox>::TryMake(allocator, allocator);
    if (!combo) {
        return Result<SharedPtr<Element>>::Failure(combo.Error());
    }

    auto height = combo.Value()->SetMaxListHeight(maxListHeight_);
    if (!height) {
        return Result<SharedPtr<Element>>::Failure(height.Error());
    }

    combo.Value()->SetOnOpening(
        Delegate<void()>::CreateLambda([&objects, owner = Handle()]() noexcept {
            auto widget = objects.ResolveForWrite<ComboBoxWidgetBase>(objects.OwnerAccess(), owner);
            if (widget) {
                widget.Value().Get().Value()->opening_.Broadcast(
                    {objects, objects.OwnerAccess(), owner});
            }
        }));
    combo.Value()->SetOptionFactory(ComboBox::MakeOption::CreateLambda(
        [&objects, owner = Handle()](usize i, bool display) noexcept {
            auto widget = objects.ResolveForWrite<ComboBoxWidgetBase>(objects.OwnerAccess(), owner);
            return widget ? widget.Value().Get().Value()->MakeOption(objects, i, display)
                          : Result<SharedPtr<Element>>::Failure(widget.Error());
        }));
    combo.Value()->SetOnSelectionChanged(Delegate<void(int32, SelectionCause)>::CreateLambda(
        [&objects, owner = Handle(), native = combo.Value().Get()](int32 index,
                                                                   SelectionCause cause) noexcept {
            auto widget = objects.ResolveForWrite<ComboBoxWidgetBase>(objects.OwnerAccess(), owner);
            if (widget) {
                auto* value = widget.Value().Get().Value();
                if (value->CachedElement().Get() == native) {
                    value->selectedIndex_ = index;
                    value->LogNotifyFailure(
                        value->NotifyChanged<&ComboBoxWidgetBase::selectedIndex_>(),
                        "selectedIndex");
                    value->selectionChanged_.Broadcast({objects, objects.OwnerAccess(), owner},
                                                       index, ToWidgetSelectionCause(cause));
                }
            }
        }));
    auto status = combo.Value()->Refresh(OptionCount(), selectedIndex_);
    return status ? Result<SharedPtr<Element>>::Success(Move(combo.Value()))
                  : Result<SharedPtr<Element>>::Failure(status.Error());
}

Result<void> ComboBoxWidgetBase::ClearSelection(ObjectRegistry& objects) noexcept {
    return SetSelectedIndex(objects, -1);
}

Result<void> ComboBoxWidgetBase::RefreshOptions() noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ComboBox>(*live).Refresh(OptionCount(), selectedIndex_)
                : Result<void>::Success();
}

Result<void> ComboBoxWidgetBase::Open() noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<ComboBox>(*live).Open()
                : Result<void>::Failure(ErrorCode::NotReady);
}

void ComboBoxWidgetBase::Close() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<ComboBox>(*live).Close();
    }
}

Event<>& ComboBoxWidgetBase::OnOpening() noexcept {
    return opening_;
}

Result<void> ComboBoxWidgetBase::SetMaxListHeight(float height) noexcept {
    if (!math::IsFinite(height) || height <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    maxListHeight_ = height;
    if (auto live = CachedElement()) {
        return StaticElementCast<ComboBox>(*live).SetMaxListHeight(height);
    }

    return Result<void>::Success();
}

bool ComboBoxWidgetBase::IsOpen() const noexcept {
    auto live = CachedElement();
    return live && StaticElementCast<ComboBox>(*live).IsOpen();
}

void ComboBoxWidgetBase::ReleaseElements() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<ComboBox>(*live).DisconnectModel();
    }

    Widget::ReleaseElements();
}

} // namespace rocks::ui
