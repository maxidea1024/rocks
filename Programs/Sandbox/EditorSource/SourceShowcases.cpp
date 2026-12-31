#include "SourceShowcases.h"

#include "PlumeSpritesShowcase.h"
#include "TerrainDisplayShowcase.h"
#include "TerrainHolesShowcase.h"
#include "TerrainMountainShowcase.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogSourceShowcases{"Sandbox.SourceShowcase"};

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
        // 단계 구동·캡처·판정은 레벨 검사(PU6e3 — 10.20.4절)가 맡는다. 그 전에는 캡처 실행을 받지
        // 않는다.
        if (capturePath != nullptr) {
            Log::Error(LogSourceShowcases,
                       "--showcase plume-sprites does not capture before its level check");
            return Result<UniquePtr<SourceShowcase>>::Failure(ErrorCode::Unsupported);
        }

        return AsSourceShowcase(
            UniquePtr<PlumeSpritesShowcase>::TryMake(allocator, allocator, packages));
    case SandboxShowcase::None:
    case SandboxShowcase::Materials:
    case SandboxShowcase::SkyCarrier:
    case SandboxShowcase::LightingRoom:
    case SandboxShowcase::TextureStreaming:
    case SandboxShowcase::TextureStreamingWhole:
        break;
    }

    return Result<UniquePtr<SourceShowcase>>::Failure(ErrorCode::InvalidArgument);
}

} // namespace sandbox
