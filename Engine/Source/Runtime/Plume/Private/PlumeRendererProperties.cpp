#include <Plume/PlumeRendererProperties.h>

#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>

namespace rocks {

namespace {

// enabledBinding의 값 타입이다(UE RendererEnabledBinding — bool, 기본 이름 없음).
constexpr StringView RendererEnabledType = "bool";

} // namespace

PlumeRendererProperties::PlumeRendererProperties(Allocator& allocator) noexcept
    : enabledBinding(allocator, StringView(), RendererEnabledType) {
}

PlumeRendererSourceMode PlumeRendererProperties::SourceMode() const noexcept {
    return PlumeRendererSourceMode::Particles;
}

const PlumeSpriteRendererProperties* PlumeRendererProperties::AsSprite() const noexcept {
    return nullptr;
}

const PlumeRibbonRendererProperties* PlumeRendererProperties::AsRibbon() const noexcept {
    return nullptr;
}

const PlumeMeshRendererProperties* PlumeRendererProperties::AsMesh() const noexcept {
    return nullptr;
}

const PlumeLightRendererProperties* PlumeRendererProperties::AsLight() const noexcept {
    return nullptr;
}

Result<bool>
PlumeRendererProperties::MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                              PlumeBoundsCalculator& out,
                                              PlumeRendererBoundsNames& names) const noexcept {
    (void)input;
    (void)out;
    (void)names;
    return Result<bool>::Success(false);
}

Result<void>
PlumeRendererProperties::CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                                Array<String>& out) const noexcept {
    PlumeResolvedBinding resolved(out.GetAllocator());
    if (auto made =
            PlumeResolveBinding(enabledBinding, SourceMode(), context.sourceEmitterName, resolved);
        !made) {
        return made;
    }

    if (resolved.bound && !out.TryPushBack(Move(resolved.parameterName))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void>
PlumeRendererProperties::CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                                   Array<String>& out) const noexcept {
    (void)context;
    (void)out;
    return Result<void>::Success();
}

bool PlumeRendererProperties::NeedsPreciseMotionVectors(
    const PlumeRendererBindingContext& context) const noexcept {
    if (motionVectorSetting == PlumeRendererMotionVectorSetting::AutoDetect) {
        return context.renderDefaults.preciseMotionVectors;
    }

    return motionVectorSetting == PlumeRendererMotionVectorSetting::Precise;
}

} // namespace rocks
