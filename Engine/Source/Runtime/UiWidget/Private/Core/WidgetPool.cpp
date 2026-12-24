#include "../Extensions/ExtensionObjectName.h"
#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <UiWidget/Core/WidgetPool.h>

#include <UiWidget/Core/UserWidget.generated.h>

namespace rocks::ui {

namespace {

// 소유 Widget 아래에 만드는 엔트리의 이름이다(겹치면 PoolEntry_2, …).
constexpr StringView PoolEntryName = "PoolEntry";

// type의 UserWidget을 owner 아래에 만든다. owner가 비었으면 outer 없이 만든다.
Result<RootRef<UserWidget>> CreatePoolEntry(ObjectRegistry& objects, TypeId type,
                                            ObjectHandle owner) noexcept {
    const auto access = objects.OwnerAccess();
    if (owner.IsNull()) {
        return objects.NewObject<UserWidget>(access, type);
    }

    StringBuilder<> name(objects.ObjectAllocator());
    if (auto found = FindFreeChildName(objects, owner, PoolEntryName, name); !found) {
        return Result<RootRef<UserWidget>>::Failure(found.Error());
    }

    return objects.NewObject<UserWidget>(access, type, owner, name.View());
}

} // namespace

WidgetPool::WidgetPool(ObjectRegistry& objects, TypeId widgetClass,
                       ObjectHandle owningWidget) noexcept
    : objects_(objects), widgetClass_(widgetClass), owningWidget_(owningWidget),
      entries_(objects.ObjectAllocator()) {
}

// 여기서 ReleaseElements를 부르면 OnDestruct(사용자 hook)가 소멸자 안에서 돈다. Element만 놓으면
// UserWidget Element가 앱의 해체 대기열로 미룬다(Docs/Design/UiToolkit 21.4절).
WidgetPool::~WidgetPool() noexcept = default;

usize WidgetPool::ActiveCount() const noexcept {
    return activeCount_;
}

usize WidgetPool::InactiveCount() const noexcept {
    return entries_.Size() - activeCount_;
}

Result<WidgetPoolEntry> WidgetPool::Acquire() noexcept {
    if (updating_) {
        return Result<WidgetPoolEntry>::Failure(ErrorCode::Busy);
    }

    updating_ = true;
    ROCKS_ON_SCOPE_EXIT {
        updating_ = false;
    };

    const auto access = objects_.OwnerAccess();
    const bool create = activeCount_ == entries_.Size();
    RootRef<UserWidget> created;
    if (create) {
        auto object = CreatePoolEntry(objects_, widgetClass_, owningWidget_);
        if (!object) {
            return Result<WidgetPoolEntry>::Failure(object.Error());
        }

        created = Move(object.Value());
    }

    const auto handle = create ? created.Handle() : entries_[activeCount_].widget.Handle();
    auto borrowed = objects_.ResolveForWrite<UserWidget>(access, handle);
    if (!borrowed) {
        return Result<WidgetPoolEntry>::Failure(borrowed.Error());
    }

    // 풀의 소유 Widget에서 가장 가까운 소유 플레이어를 준다(UE FUserWidgetPool이 OwningWidget으로
    // CreateWidget — Docs/Design/UiToolkit 51.5절).
    auto* entry = borrowed.Value().Get().Value();
    if (entry->OwningPlayer().IsNull() && !owningWidget_.IsNull()) {
        auto player = UserWidget::NearestOwningPlayer(objects_, owningWidget_);
        if (!player.IsNull()) {
            auto set = entry->SetOwningPlayer(objects_, player);
            if (!set) {
                return Result<WidgetPoolEntry>::Failure(set.Error());
            }
        }
    }

    auto element = entry->TakeElement(objects_);
    if (!element) {
        return Result<WidgetPoolEntry>::Failure(element.Error());
    }

    if (create) {
        auto added = entries_.TryPushBack(Entry{Move(created), element.Value()});
        if (!added) {
            return Result<WidgetPoolEntry>::Failure(added.Error());
        }
    } else {
        entries_[activeCount_].element = element.Value();
    }

    ++activeCount_;
    return Result<WidgetPoolEntry>::Success({handle, Move(element.Value())});
}

Result<void> WidgetPool::Release(ObjectHandle widget, bool cacheElement) noexcept {
    if (updating_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize i = 0; i < activeCount_; ++i) {
        auto& entry = entries_[i];
        if (entry.widget.Handle() != widget) {
            continue;
        }

        if (entry.element->Parent()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        updating_ = true;
        ROCKS_ON_SCOPE_EXIT {
            updating_ = false;
        };

        if (!cacheElement) {
            auto borrowed = objects_.ResolveForWrite<UserWidget>(objects_.OwnerAccess(), widget);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            borrowed.Value().Get().Value()->ReleaseElements();
            entry.element.Reset();
        }

        --activeCount_;
        if (i != activeCount_) {
            Entry other = Move(entries_[activeCount_]);
            entries_[activeCount_] = Move(entry);
            entry = Move(other);
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> WidgetPool::Reset() noexcept {
    if (updating_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    updating_ = true;
    ROCKS_ON_SCOPE_EXIT {
        updating_ = false;
    };
    for (auto& entry : entries_) {
        if (entry.element) {
            if (auto* parent = entry.element->Parent()) {
                (void)parent->RemoveChild(*entry.element);
            }

            auto widget =
                objects_.ResolveForWrite<UserWidget>(objects_.OwnerAccess(), entry.widget.Handle());
            if (widget) {
                widget.Value().Get().Value()->ReleaseElements();
            }
        }
    }

    entries_.Clear();
    activeCount_ = 0;
    return Result<void>::Success();
}

} // namespace rocks::ui
