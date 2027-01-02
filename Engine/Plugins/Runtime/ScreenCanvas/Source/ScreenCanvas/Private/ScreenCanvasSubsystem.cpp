#include <ScreenCanvas/ScreenCanvasSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/FindAssetManager.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <UiFramework/Application/Application.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/WorldWidgetSubsystem.h>

#include "ScreenCanvasLayer.h"
#include "ScreenCanvasTarget.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScreenCanvasSubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogScreenCanvas{"ScreenCanvas"};

} // namespace

// 플레이어 하나의 화면이다.
struct ScreenCanvasSubsystem::PlayerScreen {
    PlayerScreen(ObjectHandle owner, SharedPtr<ScreenCanvasLayer> shown,
                 Allocator& allocator) noexcept
        : player(owner), layer(Move(shown)), labels(allocator, ui::LabelSharing::PerFrame),
          images(allocator), fonts(allocator) {
    }

    ObjectHandle player;
    SharedPtr<ScreenCanvasLayer> layer;
    ui::ShapedLabelPool labels;
    ScreenCanvasImages images;
    ScreenCanvasFonts fonts;
};

ScreenCanvasSubsystem::ScreenCanvasSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), sources_(allocator), screens_(allocator) {
}

ScreenCanvasSubsystem::~ScreenCanvasSubsystem() noexcept = default;

WorldSubsystemType ScreenCanvasSubsystem::Type() noexcept {
    // 화면을 거는 Subsystem보다 먼저 정리되어 스스로 뗀다.
    static const SubsystemKey after[] = {SubsystemKeyOf<ui::WorldWidgetSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ScreenCanvasSubsystem>();
    type.name = "ScreenCanvas";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ScreenCanvasSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WorldSubsystemGameOnly;
    type.optionalDependencies = Span<const SubsystemKey>(after);
    return type;
}

Result<void> ScreenCanvasSubsystem::Initialize(World& world) noexcept {
    // 엔진 없이 만든 World에는 화면이 없을 수 있다. 그때는 소스를 받기만 한다.
    if (auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>(); widgets != nullptr) {
        if (auto attached = widgets->SetScreenDrawer(this); !attached) {
            return attached;
        }
    }

    world_ = &world;
    assets_ = FindAssetManager(world);
    return Result<void>::Success();
}

void ScreenCanvasSubsystem::Deinitialize(World& world) noexcept {
    auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>();
    if (widgets != nullptr && widgets->ScreenDrawer() == this) {
        (void)widgets->SetScreenDrawer(nullptr);
    }

    // Element는 화면이 다음에 비울 때까지 남을 수 있다.
    for (const auto& screen : screens_) {
        screen->layer->Clear();
    }

    screens_.Clear();
    sources_.Clear();
    world_ = nullptr;
    assets_ = nullptr;
}

Result<void> ScreenCanvasSubsystem::AddSource(ScreenCanvasSource& source, int32 priority) noexcept {
    if (drawing_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    usize place = 0;
    for (usize index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].source == &source) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        place = sources_[index].priority <= priority ? index + 1 : place;
    }

    return sources_.TryInsert(SourceEntry{&source, priority, false}, place);
}

Result<void> ScreenCanvasSubsystem::RemoveSource(ScreenCanvasSource& source) noexcept {
    if (drawing_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (usize index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].source == &source) {
            return sources_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<ScreenCanvasSubsystem::PlayerScreen*>
ScreenCanvasSubsystem::EnsureScreen(const ui::ScreenDrawContext& context) noexcept {
    using Found = Result<PlayerScreen*>;
    PlayerScreen* found = nullptr;
    for (usize index = screens_.Size(); index > 0; --index) {
        PlayerScreen& screen = *screens_[index - 1];
        if (screen.player == context.player) {
            found = &screen;
        } else if (!context.viewport.PlayerLayer(screen.player)) {
            // 화면에서 빠진 플레이어의 것을 놓는다.
            (void)screens_.TryRemoveAt(index - 1);
        }
    }

    if (found != nullptr) {
        return Found::Success(found);
    }

    auto layer = SharedPtr<ScreenCanvasLayer>::TryMake(allocator_, allocator_);
    if (!layer) {
        return Found::Failure(layer.Error());
    }

    auto made = UniquePtr<PlayerScreen>::TryMake(allocator_, context.player, Move(layer.Value()),
                                                 allocator_);
    if (!made) {
        return Found::Failure(made.Error());
    }

    found = made.Value().Get();
    if (auto added = screens_.TryPushBack(Move(made.Value())); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(found);
}

Result<SharedPtr<ui::Element>>
ScreenCanvasSubsystem::DrawPlayerScreen(const ui::ScreenDrawContext& context) noexcept {
    using Drawn = Result<SharedPtr<ui::Element>>;
    if (sources_.IsEmpty()) {
        screens_.Clear();
        return Drawn::Success({});
    }

    auto ensured = EnsureScreen(context);
    if (!ensured) {
        return Drawn::Failure(ensured.Error());
    }

    PlayerScreen& screen = *ensured.Value();
    const ui::Application& app = context.viewport.App();
    screen.labels.SetTextShaper(context.shaper);
    if (auto begun = screen.labels.Begin(); !begun) {
        return Drawn::Failure(begun.Error());
    }

    screen.images.Begin(app.GetAssetResolver());
    screen.fonts.Begin(assets_);
    ui::PaintList& list = screen.layer->Next();
    app.PreparePaintList(list);
    const ScreenCanvasTarget target{context,       list,         screen.labels,
                                    screen.images, screen.fonts, context.viewport.Scale(),
                                    world_};
    // 화면 밖으로 넘치지 않게 자른다.
    const Vec2 origin = context.view.rectMin;
    if (auto clipped = list.PushClip(
            ui::Geometry::Root(context.view.rectSize, {1, 0, 0, 1, origin.x, origin.y}));
        !clipped) {
        return Drawn::Failure(clipped.Error());
    }

    bool outOfMemory = false;
    drawing_ = true;
    for (SourceEntry& entry : sources_) {
        // 변환과 오류가 다음 소스로 새지 않게 소스마다 새로 만든다.
        ScreenCanvas canvas(target);
        entry.source->DrawScreen(canvas);
        const ErrorCode error = canvas.FirstError();
        outOfMemory = error == ErrorCode::OutOfMemory;
        if (outOfMemory) {
            break;
        }

        if (error != ErrorCode::None && !entry.warned) {
            entry.warned = true;
            Log::Warning(LogScreenCanvas,
                         "World {World}: a screen canvas source of priority {Priority} drew "
                         "something that is not shown: {Error}",
                         world_->Name(), entry.priority, ErrorCodeName(error));
        }
    }

    drawing_ = false;
    list.PopClip();
    screen.labels.Trim();
    if (outOfMemory) {
        return Drawn::Failure(ErrorCode::OutOfMemory);
    }

    screen.layer->Finish();
    return Drawn::Success(SharedPtr<ui::Element>(screen.layer));
}

} // namespace rocks
