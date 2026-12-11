#include "UiMaterialRows.h"

#include "../DemoLog.h"
#include "EffectsPage.h"
#include "GalleryMaterials.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui::gallery {

namespace {

// 진행 막대 크기와 무대 안 여백(가운데 띠 — EffectStageSize 240×90)이다.
constexpr Vec2 ProgressBarSize{200, 24};
constexpr Vec4 ProgressBarInset{20, 33, 20, 33};
// 트랙 파라미터 이름이다(M_UiProgress — GalleryContent/Sources/Materials).
constexpr StringView ProgressParameter = "Progress";
constexpr StringView FillColorParameter = "FillColor";

// 재생을 멈춘다(숨은 탭 — 매 프레임 SetScalar가 창을 다시 그리게 하지 않는다).
void StopProgress(UiMaterialSample& sample, GalleryWidgetHost& host) noexcept {
    sample.progressPlayer.Reset();
    (void)host.Edit<UserWidget>(sample.progressOwner, [](UserWidget& owner) noexcept {
        owner.StopAllAnimations();
        return Result<void>::Success();
    });
}

// 재생을 붙은 뒤에 처음부터 시작한다(UserWidget::QueuePlayAnimation은 창 트리에 붙은 뒤 — 26.3절).
void StartProgress(UiMaterialSample& sample, GalleryWidgetHost& host) noexcept {
    auto played = host.Edit<UserWidget>(sample.progressOwner, [&](UserWidget& owner) noexcept {
        owner.StopAllAnimations();
        return host.Edit<WidgetAnimation>(
            sample.progressAnimation.Handle(), [&](WidgetAnimation& clip) noexcept {
                auto player = owner.QueuePlayAnimation(host.Objects(), clip, {.loops = 0});
                if (!player) {
                    return Result<void>::Failure(player.Error());
                }

                sample.progressPlayer = player.Value();
                return Result<void>::Success();
            });
    });
    if (!played) {
        Log::Warning(LogUiDemo, "The UI material progress track could not play: {Error}",
                     ErrorCodeName(played.Error()));
    }
}

// 진행 막대: UserWidget 안 ImageWidget + M_UiProgress brush, Progress·FillColor 머티리얼 트랙.
Result<SharedPtr<Element>> MakeProgress(GalleryContext& context, GalleryWidgetHost& host,
                                        UiMaterialSample& sample) noexcept {
    auto brush = context.materials->MakeBrush(GalleryMaterial::Progress);
    if (!brush) {
        return Result<SharedPtr<Element>>::Failure(brush.Error());
    }

    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto user = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    auto clip = objects.NewObject<WidgetAnimation>(access, GeneratedType<WidgetAnimation>::Id());
    if (!user || !clip) {
        return Result<SharedPtr<Element>>::Failure(!user ? user.Error() : clip.Error());
    }

    sample.host = &host;
    sample.progressOwner = user.Value().Handle();
    sample.progressAnimation = Move(clip.Value());
    auto kept = host.Keep(Move(user.Value()));
    ObjectHandle tree{};
    if (kept) {
        kept = host.Edit<UserWidget>(sample.progressOwner, [&](UserWidget& widget) noexcept {
            auto ready = widget.Initialize(objects);
            tree = widget.Tree();
            return ready;
        });
    }

    Guid imageId{};
    if (kept) {
        kept = host.Edit<WidgetTree>(tree, [&](WidgetTree& widgets) noexcept {
            auto image =
                widgets.ConstructWidget(objects, GeneratedType<ImageWidget>::Id(), "Progress");
            if (!image) {
                return Result<void>::Failure(image.Error());
            }

            sample.progressImage = image.Value().Handle();
            auto set =
                host.Edit<ImageWidget>(sample.progressImage, [&](ImageWidget& widget) noexcept {
                    imageId = widget.StableId();
                    Brush drawn;
                    drawn.imageSize = ProgressBarSize;
                    auto applied = widget.SetBrush(drawn);
                    if (applied) {
                        widget.SetMaterialBrush(brush.Value());
                        sample.progressBrush = brush.Value();
                    }

                    return applied;
                });
            if (!set) {
                return set;
            }

            return widgets.SetRoot(objects, sample.progressImage);
        });
    }

    // 트랙: Progress 0 -> 1, FillColor R 0.2 -> 0.9(같은 길이 — 이름은 위젯 호스트 pool, 41.15절
    // b7b1 2항).
    TangentCurve progress(context.allocator);
    TangentCurve red(context.allocator);
    const auto key = [&kept](TangentCurve& curve, float time, float value) noexcept {
        if (!kept) {
            return;
        }

        auto added = curve.TryAddKey(time, value);
        if (!added) {
            kept = Result<void>::Failure(added.Error());
        }
    };
    key(progress, 0, 0);
    key(progress, UiMaterialProgressSeconds, 1);
    key(red, 0, UiMaterialFillRedFrom);
    key(red, UiMaterialProgressSeconds, UiMaterialFillRedTo);
    auto progressName = host.Names().TryIntern(ProgressParameter);
    auto fillName = host.Names().TryIntern(FillColorParameter);
    if (kept && (!progressName || !fillName)) {
        kept = Result<void>::Failure(!progressName ? progressName.Error() : fillName.Error());
    }

    if (kept) {
        kept = host.Edit<WidgetAnimation>(
            sample.progressAnimation.Handle(), [&](WidgetAnimation& animation) noexcept {
                auto set = animation.SetDuration(UiMaterialProgressSeconds);
                if (set) {
                    set =
                        animation.SetMaterialTrack(imageId, WidgetAnimationChannel::MaterialScalar,
                                                   progressName.Value(), progress);
                }

                if (set) {
                    set = animation.SetMaterialTrack(
                        imageId, WidgetAnimationChannel::MaterialVectorR, fillName.Value(), red);
                }

                return set;
            });
    }

    if (!kept) {
        return Result<SharedPtr<Element>>::Failure(kept.Error());
    }

    return host.Take(sample.progressOwner);
}

// retainer 물결: 두 색 띠를 OffscreenLayer에 담고 effect material로 합성한다(이름 없음 연결 —
// Texture 파라미터가 Surface 하나).
Result<SharedPtr<Element>> MakeRipple(GalleryContext& context, UiMaterialSample& sample) noexcept {
    Allocator& allocator = context.allocator;
    auto brush = context.materials->MakeBrush(GalleryMaterial::RetainerRipple);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto bands = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto left = MakeBlock(context, "Ripple", ThemeSlot::AccentBlue);
    auto right = MakeBlock(context, "Surface", ThemeSlot::AccentOrange);
    if (const ErrorCode error = FirstError(brush, layer, bands, left, right);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    auto added =
        bands.Value()->TryAddSlot(left.Value(), {.rule = StackSizeRule::Fill, .weight = 1});
    if (added) {
        added =
            bands.Value()->TryAddSlot(right.Value(), {.rule = StackSizeRule::Fill, .weight = 1});
    }

    if (added) {
        added =
            layer.Value()->Construct({.content = bands.Value(), .effectMaterial = brush.Value()});
    }

    if (!added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    sample.ripple = layer.Value();
    return MakeEffectStage(context, layer.Value());
}

} // namespace

UiMaterialSample::~UiMaterialSample() noexcept {
    if (host == nullptr || progressOwner.IsNull()) {
        return;
    }

    if (ticker) {
        ticker->SetOnAttached({});
        ticker->SetOnDetached({});
    }

    progressPlayer.Reset();
    (void)host->Edit<UserWidget>(progressOwner, [](UserWidget& owner) noexcept {
        owner.StopAllAnimations();
        owner.ReleaseElements();
        return Result<void>::Success();
    });
}

void AddUiMaterialRows(GalleryContext& context, GalleryWidgetHost& host, GalleryGrid& rows,
                       BuildStatus& status, UiMaterialSample& sample) noexcept {
    Allocator& allocator = context.allocator;
    if (context.materials == nullptr || !context.materials->IsLoaded()) {
        auto notice = MakeText(context, "Cook Programs/UiDemo/GalleryContent to see UI materials",
                               NormalFont, ColorRef::Specified(LabelColor));
        if (status.Take(notice, "UI material notice")) {
            sample.notice = true;
            rows.AddRow("UI Material", "GalleryMaterials (gallery content cook)", notice.Value());
        }

        return;
    }

    // 시간 그라디언트: Image + 머티리얼 Time. 크기 없는 ticker가 프레임마다 다시 그리게 한다.
    {
        auto brush = context.materials->MakeBrush(GalleryMaterial::TimeGradient);
        auto image = SharedPtr<Image>::TryMake(allocator, allocator);
        auto ticker = SharedPtr<MaterialTicker>::TryMake(allocator, allocator);
        if (status.Take(brush, "UI material time brush") && status.Take(image) &&
            status.Take(ticker)) {
            // Image의 원하는 크기는 brush imageSize다(0이면 칠하지 않는다).
            Brush filled;
            filled.imageSize = EffectStageSize;
            auto set = image.Value()->SetBrush(filled);
            image.Value()->SetMaterialBrush(brush.Value());
            auto stage = set ? MakeEffectStage(context, image.Value())
                             : Result<SharedPtr<Element>>::Failure(set.Error());
            if (status.Take(stage)) {
                sample.gradient = image.Value();
                sample.ticker = ticker.Value();
                sample.ticker->SetTarget(image.Value());
                const SharedPtr<Element> parts[] = {stage.Value(), ticker.Value()};
                rows.AddRow("UI Material (time)", "Image::SetMaterialBrush (material Time)", parts);
            }
        }
    }

    // 진행 막대: 머티리얼 파라미터 트랙(b5).
    {
        auto progress = MakeProgress(context, host, sample);
        auto band = progress ? PadContent(context, progress.Value(), ProgressBarInset)
                             : Result<SharedPtr<Element>>::Failure(progress.Error());
        auto stage = band ? MakeEffectStage(context, band.Value())
                          : Result<SharedPtr<Element>>::Failure(band.Error());
        if (status.Take(stage, "UI material progress")) {
            rows.AddRow("UI Material (parameter track)",
                        "WidgetAnimation::SetMaterialTrack (Progress, FillColor)", stage.Value());
        }

        // 재생은 ticker가 보이는 경로에 붙을 때마다 시작하고 숨으면 멈춘다.
        if (sample.ticker && stage) {
            UiMaterialSample* self = &sample;
            GalleryWidgetHost* owner = &host;
            sample.ticker->SetOnAttached(Delegate<void()>::CreateLambda(
                [self, owner]() noexcept { StartProgress(*self, *owner); }));
            sample.ticker->SetOnDetached(Delegate<void()>::CreateLambda(
                [self, owner]() noexcept { StopProgress(*self, *owner); }));
        }
    }

    // retainer effect material(b6).
    {
        auto stage = MakeRipple(context, sample);
        if (status.Take(stage, "UI material retainer effect")) {
            rows.AddRow("UI Material (retainer effect)",
                        "OffscreenLayer::SetEffectMaterial (Surface)", stage.Value());
        }
    }

    // LUT Noise: 내장 팩 noise 텍스처를 읽는 머티리얼(41.17절).
    {
        auto brush = context.materials->MakeBrush(GalleryMaterial::Noise);
        auto image = SharedPtr<Image>::TryMake(allocator, allocator);
        if (status.Take(brush, "UI material noise brush") && status.Take(image)) {
            Brush filled;
            filled.imageSize = EffectStageSize;
            auto set = image.Value()->SetBrush(filled);
            image.Value()->SetMaterialBrush(brush.Value());
            auto stage = set ? MakeEffectStage(context, image.Value())
                             : Result<SharedPtr<Element>>::Failure(set.Error());
            if (status.Take(stage, "UI material noise")) {
                rows.AddRow("UI Material (noise LUT)",
                            "Noise SimplexTex + GradientTex3D (builtin noise textures)",
                            stage.Value());
            }
        }
    }
}

} // namespace rocks::ui::gallery
