#include "NetLoadLevel.h"

#include "NetLoadField.h"
#include "NetLoadServer.h"

#include <Core/Move.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

namespace rocks::net {
namespace {

constexpr AssetId LoadLevelAsset{Guid{0x4e4c'4f41'444c'564c, 1}};

} // namespace

Result<void> NetLoadLevel::TrySave(NetLoadServer& server, NetLoadField& field,
                                   const NetLoadDesc& desc) noexcept {
    Engine& engine = server.GameEngine();
    WorldDesc worldDesc;
    worldDesc.name = "NetLoadLevelAuthor";
    worldDesc.seed = desc.seed;
    worldDesc.context = {0x4e4c'4f41'444c'564c, 1};
    worldDesc.timeStep = {1.0 / 60.0, 0.25, 8};
    worldDesc.objects.names = &engine.Names();
    World author(allocator_, engine.Types(), worldDesc);
    if (auto ready = author.Initialize(); !ready) {
        return ready;
    }

    const auto save = [&]() noexcept -> Result<void> {
        auto level = author.CreateLevel("Burst");
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        if (auto placed = field.TryPlaceLevel(author, level.Value()); !placed) {
            return placed;
        }

        auto bytes = SaveObjectGraph(allocator_, author.Objects(), author.Access(), level.Value());
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        bytes_ = Move(bytes.Value());
        return Result<void>::Success();
    };
    auto saved = save();
    auto closed = author.Shutdown();
    return saved ? Move(closed) : Move(saved);
}

Result<void> NetLoadLevel::TryOpen(NetLoadServer& server) noexcept {
    World& world = server.CurrentWorld();
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Result<void>::Failure(permit.Error());
    }

    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    auto root = LoadObjectGraph(allocator_, world.Objects(), server.GameEngine().Types(),
                                world.Access(), bytes_.View(), load);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    LevelAdoptOptions options;
    options.levelAsset = LoadLevelAsset;
    auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
    permit.Value().Release();
    if (!adopted) {
        return Result<void>::Failure(adopted.Error());
    }

    if (adopted.Value().failedActors != 0) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    level_ = adopted.Value().level;
    key_ = world.GetLevelNetKey(level_);
    return world.NotifyLevelAdoptionFinished(level_);
}

Result<void> NetLoadLevel::Close(NetLoadServer& server) noexcept {
    return server.CurrentWorld().DestroyLevel(level_);
}

} // namespace rocks::net
