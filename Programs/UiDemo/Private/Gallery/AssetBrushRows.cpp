#include "AssetBrushRows.h"

#include "../DemoLog.h"
#include "EffectsPage.h"
#include "GalleryMaterials.h"

#include <Core/Diagnostics/Log.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui::gallery {

namespace {

// 무대(EffectStageSize 240×90) 안 여백이다: T_UiSample(64×64)은 가운데, M_UiProgress 막대는 가운데
// 띠다.
constexpr Vec4 SampleTextureInset{88, 13, 88, 13};
constexpr Vec2 AssetBarSize{200, 24};
constexpr Vec4 AssetBarInset{20, 33, 20, 33};
// 동적 줄이 움직이는 파라미터 이름이다(M_UiProgress — GalleryContent/Sources/Materials).
constexpr StringView ProgressParameter = "Progress";

// 동적 줄 준비 callback을 건다(그 키의 lease가 Ready·Failed가 되면 Tick 안에서 한 번 부른다).
void WaitForDynamic(AssetBrushSample& sample) noexcept;

// 동적 줄에 동적 인스턴스를 만들어 Progress를 넣는다. 요소나 그 lease가 아직 없으면(탭을 아직
// 배치하지 않음) 다시 기다린다. 그 밖 실패는 Warning이다(조용히 넘어가지 않는다).
void ApplyDynamic(AssetBrushSample& sample) noexcept {
    sample.settledToken = 0;
    NamePool* names = sample.materials->Names();
    if (names == nullptr) {
        Log::Warning(LogUiDemo, "The dynamic asset material row has no gallery name pool");
        return;
    }

    ErrorCode failure = ErrorCode::None;
    auto edited = sample.host->Edit<ImageWidget>(
        sample.images[AssetBrushSample::Dynamic], [&](ImageWidget& widget) noexcept {
            auto made = widget.GetDynamicMaterial();
            if (!made) {
                failure = made.Error();
                return Result<void>::Failure(made.Error());
            }

            auto name = names->TryIntern(ProgressParameter);
            auto slot =
                name ? made.Value()->FindSlot(name.Value()) : Result<uint32>::Failure(name.Error());
            return slot ? made.Value()->SetScalar(slot.Value(), AssetBrushDynamicProgress)
                        : Result<void>::Failure(slot.Error());
        });
    if (edited) {
        sample.dynamicApplied = true;
        return;
    }

    // 탭을 아직 배치하지 않았으면(요소·lease 없음) 다시 건다. 에셋이 이미 준비됐으면 다음 Tick마다
    // 한 번 다시 시도한다 — 줄 하나의 Find·등록이라 비용은 작고, 배치되면 그친다.
    if (failure == ErrorCode::NotReady || failure == ErrorCode::NotFound) {
        WaitForDynamic(sample);
        return;
    }

    Log::Warning(LogUiDemo, "The dynamic asset material could not take its Progress value: {Error}",
                 ErrorCodeName(edited.Error()));
}

void WaitForDynamic(AssetBrushSample& sample) noexcept {
    AssetBrushSample* self = &sample;
    auto waited = sample.materials->WhenAssetSettled(
        sample.materials->AssetKey(GalleryAsset::ProgressMaterial),
        Delegate<void()>::CreateLambda([self]() noexcept { ApplyDynamic(*self); }));
    if (!waited) {
        Log::Warning(LogUiDemo,
                     "The dynamic asset material row could not wait for its asset: {Error}",
                     ErrorCodeName(waited.Error()));
        return;
    }

    sample.settledToken = waited.Value();
}

// UserWidget 안 ImageWidget 하나다: resource는 asset, 크기는 imageSize(0이면 텍스처 크기).
Result<SharedPtr<Element>> MakeAssetImage(GalleryWidgetHost& host, AssetBrushSample& sample,
                                          AssetBrushSample::Row row, AssetId asset,
                                          Vec2 imageSize) noexcept {
    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto user = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    if (!user) {
        return Result<SharedPtr<Element>>::Failure(user.Error());
    }

    sample.owners[row] = user.Value().Handle();
    auto kept = host.Keep(Move(user.Value()));
    ObjectHandle tree{};
    if (kept) {
        kept = host.Edit<UserWidget>(sample.owners[row], [&](UserWidget& widget) noexcept {
            auto ready = widget.Initialize(objects);
            tree = widget.Tree();
            return ready;
        });
    }

    if (kept) {
        kept = host.Edit<WidgetTree>(tree, [&](WidgetTree& widgets) noexcept {
            auto image =
                widgets.ConstructWidget(objects, GeneratedType<ImageWidget>::Id(), "AssetImage");
            if (!image) {
                return Result<void>::Failure(image.Error());
            }

            sample.images[row] = image.Value().Handle();
            auto set =
                host.Edit<ImageWidget>(sample.images[row], [&](ImageWidget& widget) noexcept {
                    if (auto sized = widget.SetImageSize(imageSize); !sized) {
                        return sized;
                    }

                    return widget.SetResource(asset);
                });
            if (!set) {
                return set;
            }

            return widgets.SetRoot(objects, sample.images[row]);
        });
    }

    if (!kept) {
        return Result<SharedPtr<Element>>::Failure(kept.Error());
    }

    return host.Take(sample.owners[row]);
}

// 무대에 담은 에셋 줄이다.
Result<SharedPtr<Element>> MakeAssetStage(GalleryContext& context, GalleryWidgetHost& host,
                                          AssetBrushSample& sample, AssetBrushSample::Row row,
                                          GalleryAsset which, Vec2 imageSize,
                                          const Vec4& inset) noexcept {
    const AssetId asset{context.materials->AssetKey(which).id};
    auto image = MakeAssetImage(host, sample, row, asset, imageSize);
    auto band = image ? PadContent(context, image.Value(), inset)
                      : Result<SharedPtr<Element>>::Failure(image.Error());
    return band ? MakeEffectStage(context, band.Value())
                : Result<SharedPtr<Element>>::Failure(band.Error());
}

} // namespace

AssetBrushSample::~AssetBrushSample() noexcept {
    if (materials != nullptr && settledToken != 0) {
        materials->CancelWhenAssetSettled(settledToken);
        settledToken = 0;
    }

    if (host == nullptr) {
        return;
    }

    for (const ObjectHandle& owner : owners) {
        if (owner.IsNull()) {
            continue;
        }

        (void)host->Edit<UserWidget>(owner, [](UserWidget& widget) noexcept {
            widget.ReleaseElements();
            return Result<void>::Success();
        });
    }
}

void AddAssetBrushRows(GalleryContext& context, GalleryWidgetHost& host, GalleryGrid& rows,
                       BuildStatus& status, AssetBrushSample& sample) noexcept {
    if (context.materials == nullptr || !context.materials->IsLoaded() ||
        context.materials->AssetResolver() == nullptr) {
        auto notice = MakeText(context, "Cook Programs/UiDemo/GalleryContent to see asset brushes",
                               NormalFont, ColorRef::Specified(LabelColor));
        if (status.Take(notice, "asset brush notice")) {
            sample.notice = true;
            rows.AddRow("Asset Brush", "ImageWidget::SetResource (gallery content cook)",
                        notice.Value());
        }

        return;
    }

    sample.host = &host;
    sample.materials = context.materials;

    // 텍스처 에셋: imageSize 0이면 텍스처 논리 크기다.
    {
        auto stage = MakeAssetStage(context, host, sample, AssetBrushSample::Texture,
                                    GalleryAsset::SampleTexture, {}, SampleTextureInset);
        if (status.Take(stage, "asset brush texture")) {
            rows.AddRow("Asset Brush (texture)", "ImageWidget::SetResource (T_UiSample)",
                        stage.Value());
        }
    }

    // 머티리얼 에셋: 기본 파라미터(Progress 0.5)로 그린다.
    {
        auto stage = MakeAssetStage(context, host, sample, AssetBrushSample::Material,
                                    GalleryAsset::ProgressMaterial, AssetBarSize, AssetBarInset);
        if (status.Take(stage, "asset brush material")) {
            rows.AddRow("Asset Brush (material)", "ImageWidget::SetResource (M_UiProgress)",
                        stage.Value());
        }
    }

    // 동적 인스턴스: 에셋이 준비되면 GetDynamicMaterial로 Progress를 0.25로 넣는다.
    {
        auto stage = MakeAssetStage(context, host, sample, AssetBrushSample::Dynamic,
                                    GalleryAsset::ProgressMaterial, AssetBarSize, AssetBarInset);
        if (status.Take(stage, "asset brush dynamic material")) {
            rows.AddRow("Asset Brush (dynamic)", "ImageWidget::GetDynamicMaterial (Progress 0.25)",
                        stage.Value());
            WaitForDynamic(sample);
        }
    }
}

} // namespace rocks::ui::gallery
