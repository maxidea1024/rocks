#include <WorldIntegration/Materials/MaterialProfileTable.h>

#include <Core/Move.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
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

Result<void> BuildRenderData(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const ToonProfile& profile, ToonProfileRenderData& out) noexcept {
    return BuildToonProfileRenderData(registry, access, profile, out);
}

Result<void> BuildRenderData(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const SpecularProfile& profile,
                             SpecularProfileRenderData& out) noexcept {
    return BuildSpecularProfileRenderData(registry, access, profile, out);
}

// 렌더 값을 공유하는 profile 하나의 에셋 id와 렌더 값이다.
template <class Profile, class RenderData>
Result<void> ReadProfile(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Allocator& allocator, ObjectHandle handle, AssetId& asset,
                         SharedPtr<RenderData>& out) noexcept {
    auto profile = ProfileOf<Profile>(registry, access, handle);
    if (!profile) {
        return Result<void>::Failure(profile.Error());
    }

    auto data = SharedPtr<RenderData>::TryMake(allocator);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    if (auto built = BuildRenderData(registry, access, *profile.Value(), *data.Value()); !built) {
        return built;
    }

    asset = profile.Value()->Id();
    out = Move(data.Value());
    return Result<void>::Success();
}

// 한 종류의 칸과 override(null이면 없음)를 읽는다.
template <class Profile, class RenderData>
Result<void> ReadProfiles(ObjectRegistry& registry, const ObjectAccessContext& access,
                          Span<const ObjectHandle> handles, const Result<ObjectHandle>& override,
                          Array<AssetId>& assets, Array<SharedPtr<RenderData>>& profiles,
                          AssetId& overrideAsset, SharedPtr<RenderData>& overrideData) noexcept {
    if (!override) {
        return Result<void>::Failure(override.Error());
    }

    if (!assets.TryResize(handles.Size()) || !profiles.TryResize(handles.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Allocator& allocator = profiles.GetAllocator();
    for (usize index = 0; index < handles.Size(); ++index) {
        if (auto read = ReadProfile<Profile>(registry, access, allocator, handles[index],
                                             assets[index], profiles[index]);
            !read) {
            return read;
        }
    }

    if (override.Value().IsNull()) {
        return Result<void>::Success();
    }

    return ReadProfile<Profile>(registry, access, allocator, override.Value(), overrideAsset,
                                overrideData);
}

} // namespace

Result<void> BuildMaterialProfileTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       const MaterialProfileHandles& handles, ObjectHandle material,
                                       MaterialProfileTable& out) noexcept {
    out.Clear();
    const auto fail = [&out](ErrorCode error) noexcept {
        out.Clear();
        return Result<void>::Failure(error);
    };
    const Span<const ObjectHandle> subsurfaceProfiles = handles.subsurfaceProfiles;
    if (!out.assets.TryResize(subsurfaceProfiles.Size()) ||
        !out.settings.TryResize(subsurfaceProfiles.Size())) {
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

    if (auto toon = ReadProfiles<ToonProfile>(
            registry, access, handles.toonProfiles,
            ResolveMaterialToonProfileOverride(registry, access, material), out.toonAssets,
            out.toonProfiles, out.toonOverride, out.toonOverrideProfile);
        !toon) {
        return fail(toon.Error());
    }

    if (auto specular = ReadProfiles<SpecularProfile>(
            registry, access, handles.specularProfiles,
            ResolveMaterialSpecularProfileOverride(registry, access, material), out.specularAssets,
            out.specularProfiles, out.specularOverride, out.specularOverrideProfile);
        !specular) {
        return fail(specular.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
