#include "InlineWidgetDecorator.h"

#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/RichTextWidgetDecorator.generated.h>

namespace rocks::ui {

RichTextWidgetDecorator::RichTextWidgetDecorator(Allocator& allocator) noexcept
    : RichTextBlockDecorator(allocator) {
}

Result<SharedPtr<RichTextDecorator>>
RichTextWidgetDecorator::CreateDecorator(ObjectRegistry& objects, ObjectHandle owner) noexcept {
    using Made = Result<SharedPtr<RichTextDecorator>>;
    Allocator& allocator = objects.ObjectAllocator();
    auto made =
        SharedPtr<InlineWidgetDecorator>::TryMake(allocator, allocator, objects, Handle(), owner);
    if (!made) {
        return Made::Failure(made.Error());
    }

    decorator_ = made.Value();
    return Made::Success(SharedPtr<RichTextDecorator>(made.Value()));
}

void RichTextWidgetDecorator::OnReleased(ObjectRegistry&) noexcept {
    if (const SharedPtr<InlineWidgetDecorator> decorator = Move(decorator_)) {
        decorator->Close();
    }
}

Result<RootRef<Widget>> RichTextWidgetDecorator::ConstructInlineWidget(ObjectRegistry& objects,
                                                                       ObjectHandle owner,
                                                                       TypeId type) noexcept {
    using Made = Result<RootRef<Widget>>;
    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, owner);
    if (!outer) {
        return Made::Failure(outer.Error());
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Made::Failure(tree.Error());
    }

    StringBuilder<> name(objects.ObjectAllocator());
    for (;;) {
        name.Clear();
        if (auto formatted = name.TryAppendFormat("InlineWidget{}", nextWidget_++); !formatted) {
            return Made::Failure(formatted.Error());
        }

        auto taken = objects.IsNameTaken(access, outer.Value(), name.View());
        if (!taken) {
            return Made::Failure(taken.Error());
        }

        if (!taken.Value()) {
            break;
        }
    }

    return tree.Value().Get().Value()->ConstructWidget(objects, type, name.View());
}

} // namespace rocks::ui
