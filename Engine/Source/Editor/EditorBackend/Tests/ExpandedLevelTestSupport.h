#pragma once

#include "PlacedLevelTestSupport.h"

#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/WorldSubsystemCatalog.h>

// prefab 배치를 펼치는 편집 레벨 세션 장면이다(PlacedPrefabLevelTests.cpp — 편집 World,
// TryoutPlacedPrefabTests.cpp — 그 레벨의 Tryout).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::expanded_level_test {

using namespace rocks::placed_level_test;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;

// world에서 배치가 펼친 Actor다(하나가 아니면 null).
inline ObjectHandle ExpandedIn(World& world) noexcept {
    ObjectHandle found;
    uint32 count = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (world.GetActorLedgerEntry(actor) != 0) {
            found = actor;
            ++count;
        }
    });
    return count == 1 ? found : ObjectHandle{};
}

inline constexpr uint64 MaxLevelFileBytes = uint64{1} << 24;
inline constexpr StringView GroupLevelFile = "Maps/Placed.rasset";

// prefab subsystem이 있는 catalog와 그것으로 여는 레벨 세션이다.
struct ExpandedScene {
    explicit ExpandedScene(AssetEnv& env) noexcept
        : group(env), types{PrefabSubsystem::Type()}, catalog(env.allocator) {
    }

    ~ExpandedScene() {
        levels.Reset();
        if (hasToken) {
            catalog.Remove(token);
        }
    }

    // levelAllocator는 레벨 세션(World와 기록)이 쓰는 allocator다. 이 장면보다 오래 산다. null이면
    // env의 것이다.
    bool Start(AssetEnv& env, bool withCatalog = true,
               Allocator* levelAllocator = nullptr) noexcept {
        auto added = catalog.Add("PlacedPrefabLevelTests", types);
        if (!added || !group.Start(env)) {
            return false;
        }

        token = added.Value();
        hasToken = true;
        EditorLevelSessionConfig config;
        config.assets = &group.base.session;
        config.types = &env.types;
        config.names = &env.names;
        config.subsystemCatalog = withCatalog ? &catalog : nullptr;
        Allocator& owned = levelAllocator != nullptr ? *levelAllocator : env.allocator;
        auto made = UniquePtr<EditorLevelSession>::TryMake(env.allocator, owned, config);
        if (!made) {
            return false;
        }

        levels = Move(made.Value());
        return true;
    }

    // 편집 World의 ExpandedIn이다.
    ObjectHandle Expanded() noexcept {
        return ExpandedIn(*levels->GetWorld());
    }

    bool ReadLevelFile(Array<uint8>& out) noexcept {
        const String path = group.base.ContentPath(GroupLevelFile);
        bool existed = false;
        return ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxLevelFileBytes, out,
                             existed) &&
               existed;
    }

    bool SaveSettled() noexcept {
        World& world = *levels->GetWorld();
        return (world.IsSettled() || world.Settle()) && levels->Save();
    }

    GroupScene group;
    WorldSubsystemType types[1];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    UniquePtr<EditorLevelSession> levels;
    bool hasToken = false;
};

} // namespace rocks::expanded_level_test

#endif
