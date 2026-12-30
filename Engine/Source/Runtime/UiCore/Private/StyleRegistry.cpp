#include <UiCore/StyleRegistry.h>

namespace rocks::ui {

StyleRegistry::StyleRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), sets_(allocator) {
}

Result<void> StyleRegistry::Register(StringView name, const SharedPtr<StyleSet>& set) noexcept {
    if (name.IsEmpty() || !set) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (auto& entry : sets_) {
        if (SameStyleName(entry.name.View(), name)) {
            // 빠지는 집합의 revision을 접어 넣어 합이 줄지 않게 한다.
            revision_ += entry.set->Revision() + 1;
            entry.set = set;
            return Result<void>::Success();
        }
    }

    ++revision_;

    String key(allocator_);
    if (auto assigned = key.TryAssign(name); !assigned) {
        return assigned;
    }

    return sets_.TryPushBack(Entry{Move(key), set});
}

void StyleRegistry::Unregister(StringView name) noexcept {
    for (usize i = 0; i < sets_.Size(); ++i) {
        if (SameStyleName(sets_[i].name.View(), name)) {
            revision_ += sets_[i].set->Revision() + 1;
            (void)sets_.TryRemoveAt(i);
            return;
        }
    }
}

SharedPtr<StyleSet> StyleRegistry::FindSet(StringView name) const noexcept {
    for (const auto& entry : sets_) {
        if (SameStyleName(entry.name.View(), name)) {
            return entry.set;
        }
    }

    return {};
}

const StyleSet* StyleRegistry::FindSetRaw(StringView name) const noexcept {
    for (const auto& entry : sets_) {
        if (SameStyleName(entry.name.View(), name)) {
            return entry.set.Get();
        }
    }

    return nullptr;
}

namespace {

template <typename Fill>
Result<void> RegisterSet(Allocator& allocator, StyleRegistry& registry, StringView name,
                         Fill&& fill) noexcept {
    auto set = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    if (!set) {
        return Result<void>::Failure(set.Error());
    }

    if (auto filled = fill(*set.Value()); !filled) {
        return filled;
    }

    return registry.Register(name, set.Value());
}

} // namespace

Result<SharedPtr<StyleRegistry>> CreateStandardStyleRegistry(Allocator& allocator,
                                                             const StyleMetrics& metrics) noexcept {
    if (!metrics.IsValid()) {
        return Result<SharedPtr<StyleRegistry>>::Failure(ErrorCode::InvalidArgument);
    }

    auto registry = SharedPtr<StyleRegistry>::TryMake(allocator, allocator);
    if (!registry) {
        return registry;
    }

    auto registered =
        RegisterSet(allocator, *registry.Value(), CoreStyleName,
                    [&metrics](StyleSet& set) noexcept { return AddCoreStyles(set, metrics); });
    if (registered) {
        registered = RegisterSet(
            allocator, *registry.Value(), EditorStyleName,
            [&metrics](StyleSet& set) noexcept { return AddEditorStyles(set, metrics); });
    }

    if (registered) {
        registered = RegisterSet(allocator, *registry.Value(), GameWidgetStyleName,
                                 [](StyleSet& set) noexcept { return AddGameWidgetStyles(set); });
    }

    if (!registered) {
        return Result<SharedPtr<StyleRegistry>>::Failure(registered.Error());
    }

    return registry;
}

Result<void> RebuildStandardStyles(Allocator& allocator, StyleRegistry& registry,
                                   const StyleMetrics& metrics) noexcept {
    if (!metrics.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 두 이름이 이미 있어야 Register가 자리만 바꾼다(할당 없음 — 둘째 교체가 실패해 반만 바뀌는
    // 일이 없다).
    if (!registry.FindSetRaw(CoreStyleName) || !registry.FindSetRaw(EditorStyleName)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto core = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    auto editor = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    if (!core || !editor) {
        return Result<void>::Failure(!core ? core.Error() : editor.Error());
    }

    auto filled = AddCoreStyles(*core.Value(), metrics);
    if (filled) {
        filled = AddEditorStyles(*editor.Value(), metrics);
    }

    if (filled) {
        filled = registry.Register(CoreStyleName, core.Value());
    }

    if (filled) {
        filled = registry.Register(EditorStyleName, editor.Value());
    }

    return filled;
}

uint64 StyleRegistry::Revision() const noexcept {
    uint64 total = revision_;
    for (const auto& entry : sets_) {
        total += entry.set->Revision();
    }

    return total;
}

} // namespace rocks::ui
