#include <Plume/PlumeRendererProperties.h>

#include <Plume/PlumeBindingNames.h>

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

bool PlumeRendererProperties::MakeBoundsCalculator(PlumeBoundsCalculator& out) const noexcept {
    (void)out;
    return false;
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
