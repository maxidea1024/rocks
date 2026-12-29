#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SelfCheckAssets.h"

#include "AssetObject.h"
#include "EditorAnimationLog.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

void ExpectSelfCheck(bool condition, StringView editor, StringView check, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorAnimation, "{Editor} self check failed: {Check}", editor, check);
        passed = false;
    }
}

Result<ObjectHandle> MakeSelfCheckAsset(EditorAssetSession& session, StringView path, TypeId type,
                                        const AssetCreateInitializer& init,
                                        Allocator& allocator) noexcept {
    AssetOperationReport report(allocator);
    const auto created = session.CreateAsset(path, type, init, report);
    return created ? OpenAssetObject(session.Packages(), report.id)
                   : Result<ObjectHandle>::Failure(created.Error());
}

Result<ObjectHandle> MakeSelfCheckClip(EditorAssetSession& session, StringView path,
                                       ObjectHandle skeleton, uint32 frames,
                                       Allocator& allocator) noexcept {
    return MakeSelfCheckAsset(
        session, path, ObjectTypeIdOf<AnimationClip>(),
        AssetCreateInitializer::CreateLambda(
            [skeleton, frames](const AssetCreateInitArgs& args) noexcept {
                ObjectRegistry& registry = args.packages.Registry();
                const ObjectAccessContext access = args.packages.Access();
                return WriteObject<AnimationClip>(
                    registry, access, args.object, [&](AnimationClip& clip) noexcept {
                        clip.source.frameCount = frames;
                        return registry.SetReference(access, args.object, clip.skeleton, skeleton);
                    });
            }),
        allocator);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
