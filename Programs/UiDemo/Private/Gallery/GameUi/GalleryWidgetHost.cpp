#include "GalleryWidgetHost.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <SubtitleUi/SubtitleUi.module.generated.h>
#include <UiScreens/Screen.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

namespace {

// 갤러리 Widget 객체 문맥 id다("GALLGAME").
constexpr ContextId GalleryWidgetContext{0x47414C4C, 0x47414D45};

} // namespace

GalleryWidgetHost::GalleryWidgetHost(Allocator& allocator) noexcept
    : allocator_(allocator), names_(allocator), types_(allocator), modules_(types_, allocator),
      widgets_(allocator), instances_(allocator) {
}

GalleryWidgetHost::~GalleryWidgetHost() noexcept {
    // 붙잡은 루트를 먼저 놓는다(등록부가 모든 RootRef보다 오래 살아야 한다).
    instances_.Clear();
    widgets_.Clear();
    tree_.Reset();
    objects_.Reset();
}

Result<void> GalleryWidgetHost::Initialize(FontText& text, NamePool* names) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    activeNames_ = names != nullptr ? names : &names_;
    auto ready = names != nullptr ? Result<void>::Success() : names_.Initialize();
    if (ready) {
        ready = RegisterScreenTypes(modules_);
    }

    if (ready) {
        ready = generated::SubtitleUi::RegisterModuleTypes(modules_);
    }

    if (!ready) {
        return ready;
    }

    RegistryOptions options;
    options.names = activeNames_;
    auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, types_,
                                                      GalleryWidgetContext, options);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator_, allocator_, text);
    if (!objects || !shaper) {
        return Result<void>::Failure(!objects ? objects.Error() : shaper.Error());
    }

    objects_ = Move(objects.Value());
    shaper_ = shaper.Value();
    const auto access = objects_->OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects_->NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree_ = Move(tree.Value());
    auto edited = Edit<WidgetTree>(tree_.Handle(), [this](WidgetTree& widgets) noexcept {
        widgets.SetTextShaper(shaper_);
        return Result<void>::Success();
    });
    if (!edited) {
        return edited;
    }

    initialized_ = true;
    return Result<void>::Success();
}

ModuleRegistration& GalleryWidgetHost::Modules() noexcept {
    return modules_;
}

ObjectRegistry& GalleryWidgetHost::Objects() noexcept {
    return *objects_;
}

Allocator& GalleryWidgetHost::GetAllocator() noexcept {
    return allocator_;
}

NamePool& GalleryWidgetHost::Names() noexcept {
    return *activeNames_;
}

const SharedPtr<TextShaper>& GalleryWidgetHost::Shaper() const noexcept {
    return shaper_;
}

Result<RootRef<Widget>> GalleryWidgetHost::ConstructRoot(TypeId type, StringView name) noexcept {
    if (!initialized_) {
        return Result<RootRef<Widget>>::Failure(ErrorCode::NotReady);
    }

    RootRef<Widget> made;
    auto built = Edit<WidgetTree>(tree_.Handle(), [&](WidgetTree& widgets) noexcept {
        auto widget = widgets.ConstructWidget(*objects_, type, name);
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        made = Move(widget.Value());
        return Result<void>::Success();
    });
    if (!built) {
        return Result<RootRef<Widget>>::Failure(built.Error());
    }

    return Result<RootRef<Widget>>::Success(Move(made));
}

Result<ObjectHandle> GalleryWidgetHost::Construct(TypeId type, StringView name) noexcept {
    auto made = ConstructRoot(type, name);
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle handle = made.Value().Handle();
    auto kept = widgets_.TryPushBack(Move(made.Value()));
    if (!kept) {
        return Result<ObjectHandle>::Failure(kept.Error());
    }

    return Result<ObjectHandle>::Success(handle);
}

Result<void> GalleryWidgetHost::Keep(RootRef<UserWidget>&& instance) noexcept {
    return instances_.TryPushBack(Move(instance));
}

void GalleryWidgetHost::Release(ObjectHandle instance) noexcept {
    for (usize i = 0; i < instances_.Size(); ++i) {
        if (instances_[i].Handle() == instance) {
            // 순서는 뜻이 없다 — 지운 자리에 마지막을 옮긴다.
            if (i + 1 != instances_.Size()) {
                instances_[i] = Move(instances_[instances_.Size() - 1]);
            }

            auto removed = instances_.TryPopBack();
            if (!removed) {
                Log::Warning(LogUiDemo, "A Game UI screen could not be released: {Error}",
                             ErrorCodeName(removed.Error()));
            }

            return;
        }
    }
}

void GalleryWidgetHost::ReleaseElements() noexcept {
    const auto release = [](Widget& widget) noexcept {
        widget.ReleaseElements();
        return Result<void>::Success();
    };
    // 뒤에서부터 자리로 돈다: 해체 통지가 화면을 놓으면(Release) 마지막 원소가 빈자리로 온다.
    for (usize i = instances_.Size(); i > 0; --i) {
        if (i <= instances_.Size()) {
            (void)Edit<Widget>(instances_[i - 1].Handle(), release);
        }
    }

    for (usize i = widgets_.Size(); i > 0; --i) {
        if (i <= widgets_.Size()) {
            (void)Edit<Widget>(widgets_[i - 1].Handle(), release);
        }
    }
}

Result<void> GalleryWidgetHost::ShareShaper(ObjectHandle user) noexcept {
    ObjectHandle tree{};
    auto found = Edit<UserWidget>(user, [&tree](UserWidget& widget) noexcept {
        tree = widget.Tree();
        return Result<void>::Success();
    });
    if (!found) {
        return found;
    }

    return Edit<WidgetTree>(tree, [this](WidgetTree& widgets) noexcept {
        widgets.SetTextShaper(shaper_);
        return Result<void>::Success();
    });
}

Result<SharedPtr<Element>> GalleryWidgetHost::Take(ObjectHandle widget) noexcept {
    SharedPtr<Element> element;
    auto taken = Edit<Widget>(widget, [&](Widget& target) noexcept {
        auto made = target.TakeElement(*objects_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        element = made.Value();
        return Result<void>::Success();
    });
    if (!taken) {
        return Result<SharedPtr<Element>>::Failure(taken.Error());
    }

    return Result<SharedPtr<Element>>::Success(Move(element));
}

} // namespace rocks::ui::gallery
