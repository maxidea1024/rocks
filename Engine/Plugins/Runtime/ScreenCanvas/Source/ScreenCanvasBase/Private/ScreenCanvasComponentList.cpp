#include <ScreenCanvasBase/ScreenCanvasComponentList.h>

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScreenCanvasComponentList)

namespace rocks {

WorldSubsystemType ScreenCanvasComponentList::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ScreenCanvasComponentList>();
    type.name = "ScreenCanvasComponents";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ScreenCanvasComponentList>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

void ScreenCanvasComponentList::Deinitialize(World& world) noexcept {
    (void)world;
    components_.Clear();
}

Result<void> ScreenCanvasComponentList::Add(ObjectHandle component) noexcept {
    return components_.TryPushBack(component);
}

void ScreenCanvasComponentList::Remove(ObjectHandle component) noexcept {
    for (usize index = 0; index < components_.Size(); ++index) {
        if (components_[index] == component) {
            (void)components_.TryRemoveAt(index);
            return;
        }
    }
}

} // namespace rocks
