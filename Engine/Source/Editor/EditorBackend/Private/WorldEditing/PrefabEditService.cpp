#include "PrefabEditService.h"

#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabExplicitSeed.h>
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

    auto made = Out::TryMake(allocator, allocator, *subsystem.Prefabs());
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
    // 문서가 먼저 사라지므로 떼지 않는다.
    document.SetInheritedTextHook({&FindInheritedText, subsystem.Prefabs()});
    return made;
}

PrefabEditService::PrefabEditService(Allocator& allocator, PrefabWorld& prefabs) noexcept
    : allocator_(allocator), prefabs_(prefabs), marks_(allocator) {
}

Result<PrefabExplicitOverrides*>
PrefabEditService::Marks(const PrefabInstanceRecord& record) noexcept {
    using Out = PrefabExplicitOverrides*;
    if (const auto* known = marks_.Find(record.key); known != nullptr) {
        return Result<Out>::Success(known->Get());
    }

    auto seeded = UniquePtr<PrefabExplicitOverrides>::TryMake(allocator_, allocator_);
    if (!seeded) {
        return Result<Out>::Failure(seeded.Error());
    }

    if (auto filled = SeedPrefabExplicitOverrides(prefabs_, record, *seeded.Value()); !filled) {
        return Result<Out>::Failure(filled.Error());
    }

    auto added = marks_.FindOrAdd(Guid(record.key), Move(seeded.Value()));
    if (!added) {
        return Result<Out>::Failure(added.Error());
    }

    return Result<Out>::Success(added.Value().value->Get());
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
