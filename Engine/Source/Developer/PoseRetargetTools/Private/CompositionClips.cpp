#include "CompositionClips.h"

#include "AssetAccess.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>

namespace rocks::clip_retarget {

namespace {

Result<void> AddClip(EditorPackageSet& set, ObjectHandle clip, CompositionClips& out) noexcept {
    AssetId id;
    auto read = ReadAsset<AnimationClip>(set, clip, [&](const AnimationClip& value) noexcept {
        id = value.Id();
        return Result<void>::Success();
    });
    if (!read) {
        return read;
    }

    for (const AssetId known : out.ids) {
        if (known == id) {
            return Result<void>::Success();
        }
    }

    return out.ids.TryPushBack(id);
}

} // namespace

Result<void> ReadCompositionClips(EditorPackageSet& set, ObjectHandle composition,
                                  CompositionClips& out) noexcept {
    return ReadAsset<AnimationComposition>(
        set, composition, [&](const AnimationComposition& value) noexcept -> Result<void> {
            out.skeleton = value.skeleton.Handle();
            for (usize index = 0; index < value.clips.Size(); ++index) {
                const ObjectHandle clip = value.clips[index];
                if (clip.IsNull()) {
                    out.isMissing = true;
                    continue;
                }

                if (auto added = AddClip(set, clip, out); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

} // namespace rocks::clip_retarget
