#include <ScreenCanvas/ScreenCanvasSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/FindAssetManager.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <ScreenCanvasBase/ScreenCanvasComponent.h>
#include <ScreenCanvasBase/ScreenCanvasComponentList.h>
#include <UiFramework/Application/Application.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "ScreenCanvasCVars.h"
#include "ScreenCanvasComponentPainter.h"
#include "ScreenCanvasComponentSource.h"
#include "ScreenCanvasHits.h"
#include "ScreenCanvasLayer.h"
#include "ScreenCanvasTarget.h"
#include "ScreenCanvasTargetDraw.h"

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
    : allocator_(allocator), sources_(allocator), components_(allocator), screens_(allocator) {
}

ScreenCanvasSubsystem::~ScreenCanvasSubsystem() noexcept = default;

WorldSubsystemType ScreenCanvasSubsystem::Type() noexcept {
    // 화면을 거는 Subsystem보다 먼저 정리되어 스스로 뗀다.
    static const SubsystemKey after[] = {SubsystemKeyOf<ui::WorldWidgetSubsystem>(),
                                         SubsystemKeyOf<GameplayWorldSubsystem>(),
                                         SubsystemKeyOf<ScreenCanvasComponentList>()};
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
    auto hits = UniquePtr<ScreenCanvasHits>::TryMake(allocator_, world, allocator_);
    if (!hits) {
        return Result<void>::Failure(hits.Error());
    }

    // 엔진 없이 만든 World에는 화면이나 플레이어가 없을 수 있다. 그때는 소스를 받기만 한다.
    auto* const widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>();
    if (widgets != nullptr) {
        if (auto attached = widgets->SetScreenDrawer(this); !attached) {
            return attached;
        }
    }

    if (auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>(); gameplay != nullptr) {
        if (auto attached = gameplay->SetScreenHitTarget(hits.Value().Get()); !attached) {
            if (widgets != nullptr) {
                (void)widgets->SetScreenDrawer(nullptr);
            }

            return attached;
        }
    }

    if (auto* const components = world.GetSubsystem<ScreenCanvasComponentList>();
        components != nullptr) {
        components->SetTargetPainter(this);
    }

    hits_ = Move(hits.Value());
    world_ = &world;
    assets_ = FindAssetManager(world);
    return Result<void>::Success();
}

void ScreenCanvasSubsystem::Deinitialize(World& world) noexcept {
    auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>();
    if (widgets != nullptr && widgets->ScreenDrawer() == this) {
        (void)widgets->SetScreenDrawer(nullptr);
    }

    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay != nullptr && hits_ && gameplay->GetScreenHitTarget() == hits_.Get()) {
        (void)gameplay->SetScreenHitTarget(nullptr);
    }

    // 목록은 이 Subsystem보다 오래 산다.
    auto* const components = world.GetSubsystem<ScreenCanvasComponentList>();
    if (components != nullptr && components->TargetPainter() == this) {
        components->SetTargetPainter(nullptr);
    }

    hits_.Reset();
    // Element는 화면이 다음에 비울 때까지 남을 수 있다.
    for (const auto& screen : screens_) {
        screen->layer->Clear();
    }

    screens_.Clear();
    sources_.Clear();
    components_.Clear();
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
            if (hits_) {
                hits_->RemoveSource(source);
            }

            return sources_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void ScreenCanvasSubsystem::MoveSource(const ScreenCanvasSource& source, int32 priority) noexcept {
    for (usize index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].source != &source) {
            continue;
        }

        SourceEntry moved = sources_[index];
        moved.priority = priority;
        (void)sources_.TryRemoveAt(index);
        usize place = 0;
        while (place < sources_.Size() && sources_[place].priority <= priority) {
            ++place;
        }

        // 방금 뺀 자리가 있어 할당하지 않는다.
        (void)sources_.TryInsert(moved, place);
        return;
    }
}

Result<void> ScreenCanvasSubsystem::AddComponentSource(ObjectHandle component) noexcept {
    auto made =
        UniquePtr<ScreenCanvasComponentSource>::TryMake(allocator_, *world_, component, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto room = components_.TryReserve(components_.Size() + 1); !room) {
        return room;
    }

    ScreenCanvasComponentSource& source = *made.Value();
    if (auto added = AddSource(source, source.Priority()); !added) {
        return added;
    }

    (void)components_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

Result<void> ScreenCanvasSubsystem::SyncComponents() noexcept {
    const auto* const list = world_->GetSubsystem<ScreenCanvasComponentList>();
    const Span<const ObjectHandle> shown =
        list != nullptr ? list->Components() : Span<const ObjectHandle>{};
    // 목록은 빠지거나 끝에 더해지기만 한다. 껐다 켠 것은 빠지고 끝에 새로 든 것과 같다.
    usize kept = 0;
    for (usize index = 0; index < components_.Size();) {
        ScreenCanvasComponentSource& source = *components_[index];
        if (kept == shown.Size() || !(shown[kept] == source.Component())) {
            (void)RemoveSource(source);
            (void)components_.TryRemoveAt(index);
            continue;
        }

        if (source.RefreshPriority()) {
            MoveSource(source, source.Priority());
        }

        ++kept;
        ++index;
    }

    for (; kept < shown.Size(); ++kept) {
        if (auto added = AddComponentSource(shown[kept]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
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
            hits_->Forget(screen.player);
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
    if (auto synced = SyncComponents(); !synced) {
        return Drawn::Failure(synced.Error());
    }

    if (sources_.IsEmpty()) {
        screens_.Clear();
        hits_->ForgetAll();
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

    // 화면 밖으로 넘치지 않게 자른다.
    const Vec2 origin = context.view.rectMin;
    const ui::Geometry area =
        ui::Geometry::Root(context.view.rectSize, {1, 0, 0, 1, origin.x, origin.y});
    const auto hits = hits_->Next(context.player);
    if (!hits) {
        return Drawn::Failure(hits.Error());
    }

    if (auto begun = hits.Value()->Begin(area); !begun) {
        return Drawn::Failure(begun.Error());
    }

    screen.images.Begin(app.GetAssetResolver());
    screen.fonts.Begin(assets_);
    ui::PaintList& list = screen.layer->Next();
    app.PreparePaintList(list);
    ScreenCanvasTarget target{context.view, list, screen.labels, screen.images, screen.fonts};
    target.dpiScale = context.viewport.Scale();
    target.player = context.player;
    target.playerIndex = context.playerIndex;
    target.world = world_;
    target.hits = hits.Value();
    if (auto clipped = list.PushClip(area); !clipped) {
        return Drawn::Failure(clipped.Error());
    }

    bool outOfMemory = false;
    drawing_ = true;
    for (SourceEntry& entry : sources_) {
        // 변환과 오류가 다음 소스로 새지 않게 소스마다 새로 만든다.
        hits.Value()->BeginSource(*entry.source);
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
                         "World {World}: something that a screen canvas source of priority "
                         "{Priority} drew or added is left out: {Error}",
                         world_->Name(), entry.priority, ErrorCodeName(error));
        }
    }

    drawing_ = false;
    if (!outOfMemory && ScreenCanvasShowsHitAreas()) {
        DrawHitAreas(target, *hits.Value());
    }

    list.PopClip();
    screen.labels.Trim();
    if (outOfMemory) {
        return Drawn::Failure(ErrorCode::OutOfMemory);
    }

    hits_->Finish(context.player);
    screen.layer->Finish();
    return Drawn::Success(SharedPtr<ui::Element>(screen.layer));
}

Result<uint64> ScreenCanvasSubsystem::DrawRecorded(const RenderTargetRef& target, Painter painter,
                                                   void* context,
                                                   Function<void(Result<void>)> done) noexcept {
    using Drawn = Result<uint64>;
    auto* const scene = world_ != nullptr ? world_->GetSubsystem<RenderSceneSubsystem>() : nullptr;
    if (scene == nullptr) {
        return Drawn::Failure(ErrorCode::Unsupported);
    }

    // 줄에 닿기 전의 실패도 열린 묶음의 실패다.
    RenderTargetScene& targets = scene->RenderTargets();
    const auto fail = [&](ErrorCode error) noexcept {
        targets.NoteGroupError(error);
        return Drawn::Failure(error);
    };
    const auto shape = targets.FindShape(target);
    if (!shape) {
        return fail(shape.Error());
    }

    const Vec2 size(static_cast<float>(shape.Value().sizeX),
                    static_cast<float>(shape.Value().sizeY));
    auto made = UniquePtr<ScreenCanvasTargetDraw>::TryMake(allocator_, allocator_, *world_, size);
    if (!made) {
        return fail(made.Error());
    }

    if (auto drawn = made.Value()->Draw(ScreenCanvasServices::Find(*world_), painter, context);
        !drawn) {
        return fail(drawn.Error());
    }

    return targets.DrawPasses(target, UniquePtr<RenderTargetPassSource>(Move(made.Value())),
                              Move(done));
}

Result<void> ScreenCanvasSubsystem::PaintTarget(ScreenCanvasComponent& component,
                                                const RenderTargetRef& target) noexcept {
    struct Painting {
        ScreenCanvasComponent& component;
        Allocator& allocator;
    };
    Painting painting{component, allocator_};
    auto drawn = DrawRecorded(target,
                              [](void* context, ScreenCanvas& canvas) noexcept {
                                  const Painting& value = *static_cast<const Painting*>(context);
                                  ScreenCanvasComponentPainter painter(canvas, value.allocator);
                                  auto painted = value.component.DrawTarget(painter, canvas.Size());
                                  // 짝이 맞지 않은 범위도 잘못된 그림이다.
                                  const bool paired = painter.Finish();
                                  return painted && !paired
                                             ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                             : Move(painted);
                              },
                              &painting, {});
    return drawn ? Result<void>::Success() : Result<void>::Failure(drawn.Error());
}

void ScreenCanvasSubsystem::HidePlayerScreen(ObjectHandle player) noexcept {
    hits_->Forget(player);
}

void ScreenCanvasSubsystem::DrawHitAreas(const ScreenCanvasTarget& target,
                                         ScreenHitList& areas) const noexcept {
    const Vec2 origin = areas.Origin();
    for (const ScreenHitList::Area& area : areas.Areas()) {
        // 잘린 자리는 눌리지 않으므로 그리지도 않는다.
        uint32 clips = 0;
        areas.ForEachClip(area, [&](const ui::Geometry& clip) noexcept {
            clips += target.list.PushClip(clip) ? 1 : 0;
        });
        ScreenCanvas canvas(target);
        {
            const auto placed = canvas.Transform(
                ui::AffineTransform2D{1, 0, 0, 1, -origin.x, -origin.y}.Compose(area.place.render));
            const StringView name = areas.NameOf(area);
            const LinearColor color = hits_->IsPointedAt(area.source, name)
                                          ? LinearColor{1, 0, 0, 1}
                                          : LinearColor{1, 1, 1, 1};
            constexpr Vec2 NameOffset{2.0f, 2.0f};
            canvas.DrawBox({Vec2{}, area.place.size}, color);
            canvas.DrawText(name, NameOffset, {.color = color, .shadow = true});
        }

        for (; clips > 0; --clips) {
            target.list.PopClip();
        }
    }
}

} // namespace rocks
