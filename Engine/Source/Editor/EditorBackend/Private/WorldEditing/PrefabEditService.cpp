#include "PrefabEditService.h"

#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabInheritedText.h>

namespace rocks::editor {

namespace {

Result<Guid> FindInheritedText(void* context, const World& world, ObjectHandle target,
                               PropertyPath path) noexcept {
    (void)world;
    return FindPrefabInheritedTextId(*static_cast<PrefabWorld*>(context), target, path);
}

} // namespace

Result<UniquePtr<PrefabEditService>> PrefabEditService::Create(Allocator& allocator,
                                                               PrefabSubsystem& subsystem,
                                                               WorldDocument& document) noexcept {
    using Out = UniquePtr<PrefabEditService>;
    if (subsystem.Prefabs() == nullptr || subsystem.Placements() == nullptr) {
        return Result<Out>::Failure(ErrorCode::NotReady);
    }

    auto made = Out::TryMake(allocator, allocator, *subsystem.Prefabs(), document.History());
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    auto sync = PrefabPlacementSync::Create(
        allocator, *subsystem.Placements(),
        PrefabPlacementInputs{&PrefabEditService::FillInput, made.Value().Get()});
    if (!sync) {
        return Result<Out>::Failure(sync.Error());
    }

    made.Value()->sync_ = Move(sync.Value());
    // 마지막에 건다. 문서가 먼저 사라지므로 떼지 않는다.
    if (auto started = made.Value()->recorder_.Start(document.Editing().Observers()); !started) {
        return Result<Out>::Failure(started.Error());
    }

    document.SetInheritedTextHook({&FindInheritedText, subsystem.Prefabs()});
    return made;
}

PrefabEditService::PrefabEditService(Allocator& allocator, PrefabWorld& prefabs,
                                     TransactionHistory& history) noexcept
    : marks_(allocator, prefabs), recorder_(allocator, prefabs, marks_, history) {
}

Result<void> PrefabEditService::FillInput(PrefabInstanceId instance,
                                          const PrefabInstanceRecord& record,
                                          PrefabPlacementCaptureInput& input, void* user) noexcept {
    (void)instance;
    auto marks = static_cast<PrefabEditService*>(user)->Marks(record);
    if (!marks) {
        return Result<void>::Failure(marks.Error());
    }

    input.explicitOverrides = marks.Value();
    return Result<void>::Success();
}

} // namespace rocks::editor
