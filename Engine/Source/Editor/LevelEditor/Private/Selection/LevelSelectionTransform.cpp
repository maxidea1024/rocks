#include "LevelSelectionTransform.h"

#include "../LevelEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace LevelSelectionTransform_cpp {

namespace {

// 기록 이름이다(UE "Snap Object to View").
constexpr StringView SnapObjectTitle = "Snap Object to View";

CommandResult Rejected(CommandIssue issue) noexcept {
    CommandResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    return result;
}

CommandResult Failed(ErrorCode error) noexcept {
    CommandResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    return result;
}

// component의 상대 자리와 회전을 열린 기록 header 안에서 쓴다.
CommandResult WritePlace(Allocator& allocator, EditorWorldSource& source,
                         const CommandHeader& header, ObjectHandle component,
                         const Transform& relative) noexcept {
    struct Field {
        StringView path;
        double value;
    };
    const Field fields[] = {
        {"relativeTransform.rotation.x", relative.rotation.x},
        {"relativeTransform.rotation.y", relative.rotation.y},
        {"relativeTransform.rotation.z", relative.rotation.z},
        {"relativeTransform.rotation.w", relative.rotation.w},
        {"relativeTransform.translation.x", relative.translation.x},
        {"relativeTransform.translation.y", relative.translation.y},
        {"relativeTransform.translation.z", relative.translation.z},
    };
    World& world = *source.GetWorld();
    const ObjectHandle targets[] = {component};
    CommandResult written;
    for (const Field& field : fields) {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(world.Objects(), world.Access(), component, field.path, path)) {
            // SceneComponent에는 relativeTransform이 늘 있다.
            Log::Error(LogLevelEditor, "The selected component has no '{Field}' field", field.path);
            return Rejected(CommandIssue::UnknownField);
        }

        FieldValue value(allocator);
        value.kind = ValueKind::Float64;
        value.float64 = field.value;
        written = source.Commands().SetProperty(header, targets, path.View(), value);
        if (!written.IsSuccess()) {
            return written;
        }
    }

    return written;
}

} // namespace

} // namespace LevelSelectionTransform_cpp

using namespace LevelSelectionTransform_cpp;

bool CanMoveLevelComponent(World& world, ObjectHandle component) noexcept {
    if (world.IsPendingDestroy(component)) {
        return false;
    }

    const bool anyMobility = world.Kind() != WorldKind::Game && world.Kind() != WorldKind::Tryout;
    const auto movable =
        world.With<SceneComponent>(component, [anyMobility](SceneComponent& scene) noexcept {
            return anyMobility || scene.Mobility() == ComponentMobility::Movable;
        });
    return movable && movable.Value();
}

CommandResult MoveLevelSelectionTo(Allocator& allocator, EditorWorldSource& source,
                                   const Vec3d& location, const Quatd& rotation) noexcept {
    World* world = source.GetWorld();
    WorldDocument* document = source.Document();
    if (world == nullptr || document == nullptr) {
        return Rejected(CommandIssue::UnknownDocument);
    }

    LevelSelectionView selected(allocator);
    Array<ObjectHandle> roots(allocator);
    Result<void> read = selected.Read(*world, document->Selection().Elements());
    if (read) {
        read = selected.ManipulationRoots(*world, roots);
    }

    if (!read) {
        return Failed(read.Error());
    }

    usize kept = 0;
    for (const ObjectHandle root : roots) {
        if (CanMoveLevelComponent(*world, root)) {
            roots[kept++] = root;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)roots.TryResize(kept);
    if (roots.IsEmpty()) {
        return Rejected(CommandIssue::NoTargets);
    }

    CommandHeader header;
    header.document = document->Id();
    const CommandResult begun = source.Commands().BeginTransaction(header, SnapObjectTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    header.transactionId = begun.transactionId;
    for (const ObjectHandle root : roots) {
        auto relative = world->With<SceneComponent>(
            root, [&location, &rotation](SceneComponent& scene) noexcept {
                return scene.TryRelativeTransformForWorld(location, rotation);
            });
        const CommandResult written =
            relative ? WritePlace(allocator, source, header, root, relative.Value())
                     : Failed(relative.Error());
        if (!written.IsSuccess()) {
            (void)source.Commands().CancelTransaction(header);
            return written;
        }
    }

    return source.Commands().EndTransaction(header);
}

} // namespace rocks::editor
