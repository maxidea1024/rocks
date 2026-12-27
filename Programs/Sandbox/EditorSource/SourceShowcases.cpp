#include "SourceShowcases.h"

#include "SandboxEditorSource.h"
#include "TerrainDisplayShowcase.h"
#include "TerrainHolesShowcase.h"
#include "TerrainMountainShowcase.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

namespace sandbox {

using namespace rocks;

namespace {

template <class T>
Result<UniquePtr<SourceShowcase>> AsSourceShowcase(Result<UniquePtr<T>>&& made) noexcept {
    if (!made) {
        return Result<UniquePtr<SourceShowcase>>::Failure(made.Error());
    }

    UniquePtr<SourceShowcase> showcase = Move(made.Value());
    return Result<UniquePtr<SourceShowcase>>::Success(Move(showcase));
}

} // namespace

WorldSubsystemType SourceShowcaseWorldSubsystem() noexcept {
    return TerrainWorldSubsystem::Type();
}

Result<UniquePtr<SourceShowcase>> CreateSourceShowcase(Allocator& allocator,
                                                       SandboxShowcase showcase,
                                                       SandboxEditorSource& source,
                                                       const char* capturePath) noexcept {
    EditorPackageSet* const packages = source.Packages();
    if (packages == nullptr) {
        return Result<UniquePtr<SourceShowcase>>::Failure(ErrorCode::InvalidArgument);
    }

    switch (showcase) {
    case SandboxShowcase::TerrainHoles:
        return AsSourceShowcase(UniquePtr<TerrainHolesShowcase>::TryMake(
            allocator, allocator, *packages, capturePath != nullptr));
    case SandboxShowcase::TerrainMountain:
        return AsSourceShowcase(UniquePtr<TerrainMountainShowcase>::TryMake(
            allocator, allocator, *packages, capturePath));
    case SandboxShowcase::TerrainDisplay:
        return AsSourceShowcase(UniquePtr<TerrainDisplayShowcase>::TryMake(allocator, allocator,
                                                                           *packages, capturePath));
    case SandboxShowcase::None:
    case SandboxShowcase::Materials:
    case SandboxShowcase::SkyCarrier:
    case SandboxShowcase::LightingRoom:
        break;
    }

    return Result<UniquePtr<SourceShowcase>>::Failure(ErrorCode::InvalidArgument);
}

} // namespace sandbox
