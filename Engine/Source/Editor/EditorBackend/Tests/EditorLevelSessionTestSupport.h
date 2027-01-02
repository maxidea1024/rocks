#pragma once

#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/LogSystem.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ModuleRegistration.h>
#include <Tags/TagDictionary.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 편집 레벨 세션 시험 장면이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.6절 ST9a1):
// 레벨 세션 시험(EditorLevelSessionTests.cpp)과 편집 World 서비스
// 시험(EditorWorldServicesTests.cpp)이 같이 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_level_session_test {

using namespace rocks::editor_session_test;
using editor::CommandHeader;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::EditorWorldEndHook;
using editor::EditorWorldServices;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

inline constexpr uint64 MainLevelId = 5701;
inline constexpr uint64 OtherLevelId = 5702;
inline constexpr uint64 PlainAssetId = 5703;
inline constexpr uint64 UnknownId = 5799;
inline constexpr StringView MainLevelPath = "/Game/Maps/Main";
inline constexpr StringView OtherLevelPath = "/Game/Maps/Other";
inline constexpr StringView PlainAssetPath = "/Game/Plain";
// 다른 장면이 저장한 레벨이다(LevelScene::foreignLevel).
inline constexpr uint64 ForeignLevelId = 5704;
inline constexpr StringView ForeignLevelPath = "/Game/Maps/Foreign";
inline constexpr StringView ForeignLevelFile = "Maps/Foreign.rasset";

// 자동 저장 시험 주기(분)와 시작 시각(Unix 초 — 2026-12-11T00:00:00Z)이다.
inline constexpr uint32 LevelAutosaveMinutes = 1;
inline constexpr int64 LevelAutosaveStartUnixSeconds = 1796947200;

// World 시험 fixture 모듈(WorldTestFixtures — SaveActor 등)의 타입을 modules에 등록한다
// (EditorLevelSessionTestSupport.cpp — 손으로 쓴 헤더는 모듈 생성 헤더를 include하지 않는다).
bool RegisterLevelSceneFixtures(ModuleRegistration& modules) noexcept;

// 시험 로그 시스템 설정이다(수동 Pump, Trace까지).
inline LogSystemConfig ManualLogConfig() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    return config;
}

// 레벨 세션 장면이다: 에셋 세션(디스크 임시 프로젝트, LevelAsset hook)에 저장한 레벨 둘(Main·
// Other)과 레벨 세션. 소멸: 레벨 세션 → 에셋 세션.
struct LevelScene {
    explicit LevelScene(AssetEnv& env) noexcept
        : allocator(env.allocator), base(env, "level-session-project", "level-session-engine") {
    }

    ~LevelScene() {
        if (levels != nullptr) {
            base.session.SetPackageCloser(nullptr);
        }

        levels.Reset();
    }

    bool Start(AssetEnv& env, const WorldSubsystemCatalog* catalog = nullptr,
               config::ConfigContext* settings = nullptr, OuterSubsystemLookup outerSubsystems = {},
               EditorWorldEndHook worldEnded = {}, const tags::TagDictionary* tags = nullptr,
               EditorWorldServices* worldServices = nullptr) noexcept {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            (hasFixtures && !RegisterLevelSceneFixtures(env.modules)) ||
            (extraTypes != nullptr && !extraTypes(env.modules)) || !base.Prepare(env, nullptr) ||
            !RegisterLevelAssetHooks(base.hooks) ||
            (!foreignLevel.IsEmpty() &&
             !WriteContentFile(env.allocator, base.project, ForeignLevelFile, foreignLevel)) ||
            !base.Open(env) || !MakeLevel(env, MainLevelPath, MainLevelId) ||
            !MakeLevel(env, OtherLevelPath, OtherLevelId)) {
            return false;
        }

        EditorLevelSessionConfig config;
        config.assets = &base.session;
        config.types = &env.types;
        // 셸처럼 에셋 세션과 같은 이름 pool이다(40.5절 3).
        config.names = &env.names;
        config.subsystemCatalog = catalog;
        config.settings = settings;
        config.outerSubsystems = outerSubsystems;
        config.worldEnded = worldEnded;
        config.tags = tags;
        config.worldServices = worldServices;
        Allocator& working = sessionAllocator != nullptr ? *sessionAllocator : allocator;
        auto made = UniquePtr<EditorLevelSession>::TryMake(allocator, working, config);
        if (!made) {
            return false;
        }

        levels = Move(made.Value());
        return true;
    }

    // text에 빈 레벨을 만들어 저장하고 닫는다.
    bool MakeLevel(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        auto scope = base.session.BeginWrite();
        return path && scope &&
               NewLevelAsset(allocator, base.session.Packages(), env.types, path.Value(),
                             FixedId(id)) &&
               base.session.Packages().Save(FixedId(id), scope.Value().Lock(),
                                            EditorSaveOptions{}) &&
               base.session.Packages().Close(FixedId(id));
    }

    CommandHeader Header() const noexcept {
        CommandHeader header;
        header.document = levels->Document()->Id();
        return header;
    }

    // 열린 레벨에 SaveActor를 Spawn한다(기록 — 레벨 패키지가 dirty가 된다).
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = levels->Level();
        auto spawned = levels->StructureCommands().SpawnActor(
            Header(), GeneratedType<SaveActor>::Id(), params);
        return spawned.IsSuccess() ? spawned.created : ObjectHandle{};
    }

    // actor에 루트 SaveComponent를 둔다(기록 없이 World 직접).
    ObjectHandle GiveRoot(ObjectHandle actor) noexcept {
        World& world = *levels->GetWorld();
        auto added = world.AddComponent<SaveComponent>(actor);
        if (!added) {
            return {};
        }

        auto set = world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        return set.IsOk() ? added.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = levels->GetWorld()->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool SetScore(ObjectHandle actor, int32 score) noexcept {
        auto set = levels->GetWorld()->With<SaveActor>(
            actor, [&](SaveActor& value) noexcept { value.score = score; });
        return set.IsOk();
    }

    // score인 Actor다(없으면 null).
    ObjectHandle FindByScore(int32 score) noexcept {
        World& world = *levels->GetWorld();
        ObjectHandle found;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            auto value =
                world.With<SaveActor>(actor, [](SaveActor& saved) noexcept { return saved.score; });
            if (value && value.Value() == score) {
                found = actor;
            }
        });
        return found;
    }

    bool SaveSettled() noexcept {
        World& world = *levels->GetWorld();
        if (!world.IsSettled() && !world.Settle()) {
            return false;
        }

        return static_cast<bool>(levels->Save());
    }

    const EditorPackageInfo* Info(uint64 id) noexcept {
        return base.session.Packages().Find(FixedId(id));
    }

    Allocator& allocator;
    SessionScene base;
    UniquePtr<EditorLevelSession> levels;
    // null이 아니면 Start가 World 타입 뒤·세션 열기 전에 부르는 추가 타입 등록이다(다른 모듈 시험의
    // 타입 — 예: 지형 에디터 시험의 Terrain 타입, Docs/Design/Terrain 5.7절 TN2d4c3).
    bool (*extraTypes)(ModuleRegistration& modules) noexcept = nullptr;
    // null이 아니면 편집 세션이 쓰는 할당기다(할당 실패 시험).
    Allocator* sessionAllocator = nullptr;
    // 거짓이면 SaveActor 등 fixture 타입을 등록하지 않는다(그 타입이 든 foreignLevel은 객체를 빼고
    // 열린다).
    bool hasFixtures = true;
    // 비지 않으면 Start가 세션을 열기 전에 ForeignLevelFile로 쓰는 레벨 파일이다.
    Span<const uint8> foreignLevel{};
};

} // namespace rocks::editor_level_session_test

#endif
