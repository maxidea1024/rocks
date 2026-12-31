#include "SkeletalMeshDebugCurves.h"

#include <AnimationRuntime/CurveBlend.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

SkeletalMeshDebugCurves::SkeletalMeshDebugCurves(Allocator& allocator) noexcept
    : values(allocator), shown(allocator) {
}

Result<void> SkeletalMeshDebugCurves::Show(const CurveSet& animated) noexcept {
    // 용량을 먼저 잡으므로 아래는 실패하지 않는다.
    Result<void> made = shown.TryReserve(animated.Size() + static_cast<uint32>(values.Size()));
    made = made ? OverrideCurves(shown, animated) : Move(made);
    for (usize index = 0; made && index < values.Size(); ++index) {
        made = shown.TrySet(values[index].name, values[index].value);
    }

    return made;
}

const CurveSet& SkeletalMeshComponent::ShownCurves() const noexcept {
    return debugCurves_ ? debugCurves_->shown : ShownChannels().curves;
}

#if ROCKS_WITH_EDITOR_DATA
namespace skeletal_mesh_debug_curves {

constexpr LogCategory LogSkeletalMeshDebugCurves{"WorldIntegration.SkeletalMeshDebugCurves"};

} // namespace skeletal_mesh_debug_curves

Result<void> SkeletalMeshComponent::DebugOverrideCurves(Span<const CurveValue> values) noexcept {
    if (HasWorld() && GetWorld().Kind() != WorldKind::Editor &&
        GetWorld().Kind() != WorldKind::Preview) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (usize index = 0; index < values.Size(); ++index) {
        bool isValid = !values[index].name.IsNone() && math::IsFinite(values[index].value);
        for (usize other = 0; isValid && other < index; ++other) {
            isValid = !(values[other].name == values[index].name);
        }

        if (!isValid) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (values.IsEmpty()) {
        debugCurves_.Reset();
        return Result<void>::Success();
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshDebugCurves>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 다음 진행까지는 앞에서 보이던 커브다.
    Result<void> copied = made.Value()->values.TryAppend(values);
    copied = copied ? OverrideCurves(made.Value()->shown, ShownCurves()) : Move(copied);
    if (copied) {
        debugCurves_ = Move(made.Value());
    }

    return copied;
}

Span<const CurveValue> SkeletalMeshComponent::DebugAnimatedCurves() const noexcept {
    return ShownChannels().curves.Values();
}

void SkeletalMeshComponent::ShowDebugCurves() noexcept {
    if (!debugCurves_) {
        return;
    }

    if (auto shown = debugCurves_->Show(ShownChannels().curves); !shown) {
        Log::Warning(skeletal_mesh_debug_curves::LogSkeletalMeshDebugCurves,
                     "The curve overrides of skinned mesh {Mesh} could not be shown: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(shown.Error()));
    }
}
#endif

} // namespace rocks
