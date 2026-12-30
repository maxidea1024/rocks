#pragma once

#include "IgnisExtractFixture.h"

#include <ObjectSerialization/ObjectGraph.h>
#include <World/WorldCreationPermit.h>

namespace rocks::ignis_extract_test {

// source의 Level을 target에 편입한다(asset·instance·main은 편입 옵션이다). 실패하면 null이다.
inline ObjectHandle AdoptCopy(AssetEnv& env, TestWorld& source, World& target, AssetId asset,
                              const Guid& instance, bool main) noexcept {
    auto bytes = SaveObjectGraph(env.allocator, source.world->Objects(), source.world->Access(),
                                 source.level);
    if (!bytes) {
        return {};
    }

    Result<RootRef<Object>> loaded = Result<RootRef<Object>>::Failure(ErrorCode::NotFound);
    {
        // 바깥 생성 허가는 읽는 동안만 쥔다(편입은 World API다).
        auto permit = target.BeginExternalCreation();
        if (!permit) {
            return {};
        }

        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        loaded = LoadObjectGraph(env.allocator, target.Objects(), env.types, target.Access(),
                                 bytes.Value().View(), load);
    }

    if (!loaded) {
        return {};
    }

    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions options;
    options.levelAsset = asset;
    options.levelInstanceGuid = instance;
    options.main = main;
    auto adopted = target.AdoptLevel(Move(loaded.Value()), Move(options));
    return adopted ? level : ObjectHandle{};
}

} // namespace rocks::ignis_extract_test
