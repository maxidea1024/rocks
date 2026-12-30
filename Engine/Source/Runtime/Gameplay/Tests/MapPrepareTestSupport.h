#pragma once

// 맵 prepare·populate 시험의 공용 고정 장치다(GameMapPrepareTests·GameplayFlowTests —
// Docs/Design/EngineRuntime 18.5절, WorldSettings 4.4절, WT3). 편집 World의 새 Level(0번
// WorldSettings에 directorOverride를 적는다)을 인코딩해 두고, prepare가 그 본문을 대상 World에서
// 해석·검증해 PreparedLevel로 준비하며, populate가 AdoptPreparedLevel로 편입한다.
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/GameplayTypes.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::gameplay_test {

// 맵 하나의 본문과 prepare·populate 조작·관찰 값이다. prepare·populate context로 넘긴다.
struct PreparedMap {
    explicit PreparedMap(Allocator& allocator) noexcept : allocator(&allocator), body(allocator) {
    }

    Allocator* allocator;
    // 본문 해석에 쓰는 엔진이다(Engine::Types — 첫 prepare 전에 채운다).
    Engine* engine = nullptr;
    // 맵 WorldSettings의 directorOverride다(빈 값이면 null).
    TypeId directorOverride{};

    // 조작: prepare가 주 Level로 준비하는지, 실패할 오류(None이 아니면 그 오류), populate가
    // 편입하는지, populate가 돌려줄 오류(None이 아니면 편입하지 않고 그 오류).
    bool prepareMain = true;
    ErrorCode prepareError = ErrorCode::None;
    bool adopt = true;
    // populate가 prepared를 옮기기만 하고 편입하지 않는지다(빈 prepared만으로 편입을 가장).
    bool discard = false;
    ErrorCode populateError = ErrorCode::None;
    // prepare 시작 때 부르는 사건 기록 hook이다(선택).
    void (*onPrepare)() noexcept = nullptr;

    // 관찰: 호출 수, populate가 받은 prepared가 있었는지, 준비한 Level과 그 WorldSettings.
    uint32 prepares = 0;
    uint32 populates = 0;
    bool populateGotPrepared = false;
    ObjectHandle level;
    ObjectHandle settings;

    LevelBodyEncodeResult body;
    bool encoded = false;
};

// map.directorOverride를 적은 편집 Level을 인코딩한다(처음 한 번). 원천 World는 엔진 TypeRegistry로
// 만든 독립 편집 World다.
inline Result<void> EncodePreparedMap(PreparedMap& map) noexcept {
    if (map.encoded) {
        return Result<void>::Success();
    }

    WorldDesc desc;
    desc.name = "MapPrepareSource";
    desc.context = {0x4d505245ull, 1};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = WorldKind::Editor;
    auto created =
        UniquePtr<World>::TryMake(*map.allocator, *map.allocator, map.engine->Types(), desc);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    World& source = *created.Value();
    // 원천 World 객체는 그 문맥으로 빌린다(prepare 동안 열린 대상 World scope 안에서도).
    ObjectAccessScope access(source.Access());
    if (auto initialized = source.Initialize(); !initialized) {
        return initialized;
    }

    auto level = source.CreateLevel("Map");
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    auto settings = source.With<Level>(level.Value(), [](Level& value) noexcept {
        return value.Actors().Size() > 0 ? value.Actors()[0] : ObjectHandle{};
    });
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const TypeId director = map.directorOverride;
    auto written =
        source.With<WorldSettings>(settings.Value(), [director](WorldSettings& value) noexcept {
            value.directorOverride = ClassRef<Actor>(director);
        });
    if (!written) {
        return written;
    }

    auto encoded =
        EncodeLevelBody(*map.allocator, source.Objects(), map.engine->Types(), source.Access(),
                        level.Value(), LevelSaveConfig::Editor, map.body);
    if (!encoded) {
        return encoded;
    }

    if (auto shut = source.Shutdown(); !shut) {
        return shut;
    }

    map.encoded = true;
    return Result<void>::Success();
}

// MapPrepare: 본문을 world에서 해석·검증하고 PreparedLevel로 준비한다(prepareMain이면 주 Level).
inline Result<PreparedLevel> PrepareMap(World& world, void* context) noexcept {
    PreparedMap& map = *static_cast<PreparedMap*>(context);
    ++map.prepares;
    if (map.onPrepare != nullptr) {
        map.onPrepare();
    }

    if (map.prepareError != ErrorCode::None) {
        return Result<PreparedLevel>::Failure(map.prepareError);
    }

    if (auto encoded = EncodePreparedMap(map); !encoded) {
        return Result<PreparedLevel>::Failure(encoded.Error());
    }

    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(
        *map.allocator, world.Objects(), map.engine->Types(), world.Access(), map.body.bytes.View(),
        WorldBodyTables{map.body.description.types.View(), map.body.description.subobjects.View()},
        options);
    if (!stage) {
        return Result<PreparedLevel>::Failure(stage.Error());
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return Result<PreparedLevel>::Failure(valid.Error());
    }

    LevelAdoptOptions adopt;
    adopt.main = map.prepareMain;
    auto prepared = PrepareLevelBody(*map.allocator, world, *stage.Value(), Move(adopt));
    if (prepared) {
        map.level = prepared.Value().Level();
        auto settings = world.With<Level>(map.level, [](Level& value) noexcept {
            return value.Actors().Size() > 0 ? value.Actors()[0] : ObjectHandle{};
        });
        map.settings = settings ? settings.Value() : ObjectHandle{};
    }

    return prepared;
}

// MapPopulate: prepared를 AdoptPreparedLevel로 편입한다(adopt가 거짓이면 편입하지 않는다).
inline Result<void> AdoptMap(World& world, PreparedLevel* prepared, void* context) noexcept {
    PreparedMap& map = *static_cast<PreparedMap*>(context);
    ++map.populates;
    map.populateGotPrepared = prepared != nullptr;
    if (map.populateError != ErrorCode::None) {
        return Result<void>::Failure(map.populateError);
    }

    if (prepared != nullptr && map.discard) {
        PreparedLevel dropped = Move(*prepared);
        (void)dropped;
        return Result<void>::Success();
    }

    if (prepared == nullptr || !map.adopt) {
        return Result<void>::Success();
    }

    auto adopted = AdoptPreparedLevel(world, Move(*prepared));
    return adopted ? Result<void>::Success() : Result<void>::Failure(adopted.Error());
}

// map을 prepare·populate로 쓰는 MapDesc다.
inline MapDesc PreparedMapDesc(StringView name, PreparedMap& map) noexcept {
    MapDesc desc;
    desc.name = name;
    desc.prepare = &PrepareMap;
    desc.prepareContext = &map;
    desc.populate = &AdoptMap;
    desc.populateContext = &map;
    return desc;
}

} // namespace rocks::gameplay_test
