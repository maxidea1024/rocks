#pragma once

#include "EditorLevelSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <Platform/File.h>

// 등록되지 않은 타입의 객체가 든 레벨을 여는 시험의 공용 부품이다(Docs/Design/BuildTargets 3.15절
// BD65): fixture 타입이 있는 장면에서 레벨을 저장해 파일을 얻고, 타입이 없는 장면에 준다
// (LevelScene::foreignLevel).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_level_session_test {

// MakeLevelWithFixtures가 만드는 레벨에서 fixture 타입 없이 남는 Actor 수다(WorldSettings, 보통
// Actor).
inline constexpr uint32 KeptActors = 2;
// 그 레벨에서 빠지는 객체 수다(SaveActor와 그 SaveComponent, 보통 Actor의 root SaveComponent).
inline constexpr uint32 MissingObjects = 3;
inline constexpr uint64 MaxLevelFileBytes = uint64{1} << 20;

// SaveActor 하나와, root가 SaveComponent인 보통 Actor 하나가 든 레벨 파일을 bytes에 둔다.
inline bool MakeLevelWithFixtures(Array<uint8>& bytes) noexcept {
    AssetEnv env;
    LevelScene scene(env);
    if (!env.Ready() || !scene.Start(env) ||
        !scene.MakeLevel(env, ForeignLevelPath, ForeignLevelId) ||
        !scene.levels->Open(FixedId(ForeignLevelId))) {
        return false;
    }

    SpawnParams params;
    params.level = scene.levels->Level();
    const auto plain = scene.levels->StructureCommands().SpawnActor(
        scene.Header(), ObjectTypeIdOf<Actor>(), params);
    const ObjectHandle unknown = scene.Spawn();
    if (!plain.IsSuccess() || unknown.IsNull() || scene.GiveRoot(plain.created).IsNull() ||
        scene.GiveRoot(unknown).IsNull() || !scene.SaveSettled() || !scene.levels->Close()) {
        return false;
    }

    const String path = scene.base.ContentPath(ForeignLevelFile);
    bool exists = false;
    return ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxLevelFileBytes, bytes,
                         exists) &&
           exists;
}

} // namespace rocks::editor_level_session_test

#endif
