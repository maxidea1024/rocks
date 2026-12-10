#include <WorldIntegration/Materials/MaterialProfileTable.h>

#include <Material/MaterialReferenceTables.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// subsurface profile 객체다. null handle은 NotFound다.
Result<const SubsurfaceProfile*> ProfileOf(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle profile) noexcept {
    if (profile.IsNull()) {
        return Result<const SubsurfaceProfile*>::Failure(ErrorCode::NotFound);
    }

    auto resolved = registry.Resolve<SubsurfaceProfile>(access, profile);
    if (!resolved) {
        return Result<const SubsurfaceProfile*>::Failure(resolved.Error());
    }

    auto value = resolved.Value().Get();
    if (!value) {
        return Result<const SubsurfaceProfile*>::Failure(value.Error());
    }

    return Result<const SubsurfaceProfile*>::Success(value.Value());
}

} // namespace

Result<void> BuildMaterialProfileTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       Span<const ObjectHandle> profiles, ObjectHandle material,
                                       MaterialProfileTable& out) noexcept {
    out.Clear();
    const auto fail = [&out](ErrorCode error) noexcept {
        out.Clear();
        return Result<void>::Failure(error);
    };
    if (!out.assets.TryResize(profiles.Size()) || !out.settings.TryResize(profiles.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < profiles.Size(); ++index) {
        auto profile = ProfileOf(registry, access, profiles[index]);
        if (!profile) {
            return fail(profile.Error());
        }

        out.assets[index] = profile.Value()->Id();
        out.settings[index] = profile.Value()->settings;
    }

    auto overrideHandle = ResolveMaterialSubsurfaceProfileOverride(registry, access, material);
    if (!overrideHandle) {
        return fail(overrideHandle.Error());
    }

    if (!overrideHandle.Value().IsNull()) {
        auto profile = ProfileOf(registry, access, overrideHandle.Value());
        if (!profile) {
            return fail(profile.Error());
        }

        out.overrideProfile = profile.Value()->Id();
        out.overrideSettings = profile.Value()->settings;
    }

    return Result<void>::Success();
}

} // namespace rocks
