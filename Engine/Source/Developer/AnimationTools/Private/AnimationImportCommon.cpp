#include "AnimationImportCommon.h"

#include <Animation/AnimationClip.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks::animation_import {

Result<void> Invalid(AssetImportContext& context, uint64 detail, ErrorCode error) noexcept {
    return context.Fail(AssetDiagnosticCode::InvalidSetting, error, detail);
}

Result<void> OutOfMemory(AssetImportContext& context) noexcept {
    return context.Fail(AssetDiagnosticCode::None, ErrorCode::OutOfMemory, 0);
}

Result<Name> InternChecked(AssetImportContext& context, NamePool& names, StringView text,
                           uint64 detail) noexcept {
    auto name = names.TryIntern(text);
    if (!name) {
        (void)Invalid(context, detail, name.Error());
    }

    return name;
}

Result<ObjectHandle> OpenTyped(AssetImportContext& context, AssetId id, TypeId expected,
                               uint64 position, ObjectHandle output) noexcept {
    if (id.IsNull() && output.IsNull()) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    auto opened = output.IsNull() ? context.OpenAsset(id) : Result<ObjectHandle>::Success(output);
    if (!opened) {
        return opened;
    }

    auto type = context.Registry().AcquireType(context.Access(), opened.Value());
    if (!type) {
        (void)context.Fail(AssetDiagnosticCode::None, type.Error(), position);
        return Result<ObjectHandle>::Failure(type.Error());
    }

    if (!type.Value().IsA(expected)) {
        (void)context.Fail(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, position);
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    return opened;
}

Result<uint32> AddClip(AssetImportContext& context, AssetId clip, uint64 position,
                       Array<AssetId>& ids, Array<ObjectHandle>& handles) noexcept {
    for (uint32 index = 0; index < ids.Size(); ++index) {
        if (ids[index] == clip) {
            return Result<uint32>::Success(index);
        }
    }

    auto opened = OpenTyped(context, clip, TypeIdOf<AnimationClip>(), position);
    if (!opened) {
        return Result<uint32>::Failure(opened.Error());
    }

    const uint32 index = static_cast<uint32>(ids.Size());
    if (!ids.TryPushBack(clip) || !handles.TryPushBack(opened.Value())) {
        return Result<uint32>::Failure(OutOfMemory(context).Error());
    }

    return Result<uint32>::Success(index);
}

Result<void> AppendEvents(AssetImportContext& context, NamePool& names,
                          Span<const ClipImportEvent> events, Array<ClipEvent>& out,
                          uint64& dropped) noexcept {
    for (usize index = 0; index < events.Size(); ++index) {
        const ClipImportEvent& source = events[index];
        auto name = InternChecked(context, names, source.name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto type = InternChecked(context, names, source.type, index);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        ClipEvent event;
        event.time = source.time;
        event.duration = source.duration;
        event.track = source.track;
        event.name = name.Value();
        event.type = type.Value();
        event.triggerChance = source.triggerChance;
        event.triggerOnDedicatedServer = source.triggerOnDedicatedServer;
        event.triggerOnFollower = source.triggerOnFollower;
        event.triggerWeightThreshold = source.triggerWeightThreshold;
        event.filterType = source.filterType;
        event.filterLod = source.filterLod;
        event.immediate = source.immediate;
#if ROCKS_WITH_EDITOR_DATA
        auto slot = InternChecked(context, names, source.linkSlot, index);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        event.linkMethod = source.linkMethod;
        event.linkSlot = slot.Value();
#endif
        dropped += source.droppedProperties;
        if (!out.TryPushBack(Move(event))) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

Result<void> AppendNames(AssetImportContext& context, NamePool& names, Span<const StringView> texts,
                         Array<Name>& out) noexcept {
    for (usize index = 0; index < texts.Size(); ++index) {
        auto name = InternChecked(context, names, texts[index], index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!out.TryPushBack(name.Value())) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

Result<void> AppendCurves(AssetImportContext& context, NamePool& names,
                          Span<const ClipImportCurve> curves, Array<ClipCurve>& out) noexcept {
    for (usize index = 0; index < curves.Size(); ++index) {
        const ClipImportCurve& source = curves[index];
        if (source.curve == nullptr) {
            return Invalid(context, index);
        }

        auto name = InternChecked(context, names, source.name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        ClipCurve curve(out.GetAllocator());
        curve.name = name.Value();
        CopyCurveFlags(source, curve);
        if (!curve.curve.TryCopyFrom(*source.curve) || !out.TryPushBack(Move(curve))) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::animation_import
