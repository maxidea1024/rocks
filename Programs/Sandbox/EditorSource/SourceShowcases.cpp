#include "SourceShowcases.h"

#include "PlumeFireShowcase.h"
#include "PlumeSpritesShowcase.h"
#include "TerrainDisplayShowcase.h"
#include "TerrainHolesShowcase.h"
#include "TerrainMountainShowcase.h"

#include <Core/Error.h>
#include <Core/Move.h>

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

Result<UniquePtr<SourceShowcase>> CreateSourceShowcase(Allocator& allocator,
                                                       SandboxShowcase showcase,
                                                       EditorPackageSet& packages,
                                                       const char* capturePath) noexcept {
    switch (showcase) {
    case SandboxShowcase::TerrainHoles:
        return AsSourceShowcase(UniquePtr<TerrainHolesShowcase>::TryMake(
            allocator, allocator, packages, capturePath != nullptr));
    case SandboxShowcase::TerrainMountain:
        return AsSourceShowcase(UniquePtr<TerrainMountainShowcase>::TryMake(allocator, allocator,
                                                                            packages, capturePath));
    case SandboxShowcase::TerrainDisplay:
        return AsSourceShowcase(UniquePtr<TerrainDisplayShowcase>::TryMake(allocator, allocator,
                                                                           packages, capturePath));
    case SandboxShowcase::PlumeSprites:
        return AsSourceShowcase(
            UniquePtr<PlumeSpritesShowcase>::TryMake(allocator, allocator, packages, capturePath));
    case SandboxShowcase::PlumeFire:
        return AsSourceShowcase(
            UniquePtr<PlumeFireShowcase>::TryMake(allocator, allocator, packages, capturePath));
    case SandboxShowcase::None:
    case SandboxShowcase::Materials:
    case SandboxShowcase::SkyCarrier:
    case SandboxShowcase::LightingRoom:
    case SandboxShowcase::TextureStreaming:
    case SandboxShowcase::TextureStreamingWhole:
    case SandboxShowcase::WorldText:
        break;
    }

    return Result<UniquePtr<SourceShowcase>>::Failure(ErrorCode::InvalidArgument);
}

} // namespace sandbox
