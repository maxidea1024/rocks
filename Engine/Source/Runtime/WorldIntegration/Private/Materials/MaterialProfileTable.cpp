#include <WorldIntegration/Materials/MaterialProfileTable.h>

#include <Core/Move.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// profile 객체다. null handle은 NotFound다.
template <class Profile>
Result<const Profile*> ProfileOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle profile) noexcept {
    if (profile.IsNull()) {
        return Result<const Profile*>::Failure(ErrorCode::NotFound);
    }

    auto resolved = registry.Resolve<Profile>(access, profile);
    if (!resolved) {
        return Result<const Profile*>::Failure(resolved.Error());
    }

    auto value = resolved.Value().Get();
    if (!value) {
        return Result<const Profile*>::Failure(value.Error());
    }

    return Result<const Profile*>::Success(value.Value());
}

// toon profile 하나의 에셋 id와 렌더 값이다.
Result<void> ReadToonProfile(ObjectRegistry& registry, const ObjectAccessContext& access,
                             Allocator& allocator, ObjectHandle handle, AssetId& asset,
                             SharedPtr<ToonProfileRenderData>& out) noexcept {
    auto profile = ProfileOf<ToonProfile>(registry, access, handle);
    if (!profile) {
        return Result<void>::Failure(profile.Error());
    }

    auto data = SharedPtr<ToonProfileRenderData>::TryMake(allocator);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    if (auto built = BuildToonProfileRenderData(registry, access, *profile.Value(), *data.Value());
        !built) {
        return built;
    }

    asset = profile.Value()->Id();
    out = Move(data.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> BuildMaterialProfileTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       Span<const ObjectHandle> subsurfaceProfiles,
                                       Span<const ObjectHandle> toonProfiles, ObjectHandle material,
                                       MaterialProfileTable& out) noexcept {
    out.Clear();
    const auto fail = [&out](ErrorCode error) noexcept {
        out.Clear();
        return Result<void>::Failure(error);
    };
    if (!out.assets.TryResize(subsurfaceProfiles.Size()) ||
        !out.settings.TryResize(subsurfaceProfiles.Size()) ||
        !out.toonAssets.TryResize(toonProfiles.Size()) ||
        !out.toonProfiles.TryResize(toonProfiles.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < subsurfaceProfiles.Size(); ++index) {
        auto profile = ProfileOf<SubsurfaceProfile>(registry, access, subsurfaceProfiles[index]);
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
        auto profile = ProfileOf<SubsurfaceProfile>(registry, access, overrideHandle.Value());
        if (!profile) {
            return fail(profile.Error());
        }

        out.overrideProfile = profile.Value()->Id();
        out.overrideSettings = profile.Value()->settings;
    }

    Allocator& allocator = out.toonProfiles.GetAllocator();
    for (usize index = 0; index < toonProfiles.Size(); ++index) {
        if (auto read = ReadToonProfile(registry, access, allocator, toonProfiles[index],
                                        out.toonAssets[index], out.toonProfiles[index]);
            !read) {
            return fail(read.Error());
        }
    }

    auto toonOverride = ResolveMaterialToonProfileOverride(registry, access, material);
    if (!toonOverride) {
        return fail(toonOverride.Error());
    }

    if (!toonOverride.Value().IsNull()) {
        if (auto read = ReadToonProfile(registry, access, allocator, toonOverride.Value(),
                                        out.toonOverride, out.toonOverrideProfile);
            !read) {
            return fail(read.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
