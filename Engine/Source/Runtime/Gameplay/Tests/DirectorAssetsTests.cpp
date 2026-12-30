#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Engine/ClassAssetHolder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <TestSupport/Test.h>

// GameDirector를 만들기 전에 그 클래스가 쓰는 에셋을 상주시키는 순서의 시험이다(Docs/Design/
// ScriptRuntime/54-EI11.ko.md 54.8절): 고른 타입으로 한 번 묻고, 실패하면 World를 열지 않는다.
using namespace rocks;
namespace director_assets_tests_file {

namespace {

struct HolderProbe {
    TypeId asked{};
    int calls = 0;
    ErrorCode failure = ErrorCode::None;
};

HolderProbe holderProbe;

class RecordingHolderSubsystem final : public EngineSubsystem, public ClassAssetHolder {
public:
    Result<void> HoldDirectorAssets(TypeId director) noexcept override {
        holderProbe.asked = director;
        ++holderProbe.calls;
        return holderProbe.failure == ErrorCode::None ? Result<void>::Success()
                                                      : Result<void>::Failure(holderProbe.failure);
    }

    Span<const SubsystemKey> OuterObjectKeys() const noexcept override {
        static const SubsystemKey keys[] = {SubsystemKeyOf<ClassAssetHolder>()};
        return keys;
    }

    void* FindOuterObject(SubsystemKey key) noexcept override {
        return key == SubsystemKeyOf<ClassAssetHolder>() ? static_cast<ClassAssetHolder*>(this)
                                                         : nullptr;
    }
};

} // namespace

TEST(GameInstance_HoldsDirectorAssetsBeforeSpawn) {
    holderProbe = HolderProbe{};
    SystemAllocator allocator;
    const EngineSubsystemType subsystems[] = {
        MakeSubsystemType<EngineSubsystem, RecordingHolderSubsystem>("RecordingHolder")};
    GameInstanceConfig game;
    game.timeStep = {1.0 / 60.0, 0.25, 8};
    game.defaultMap.name = "Arena";
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    config.subsystems = subsystems;
    auto client = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
    REQUIRE(client);
    config.client = client.Value().Get();
    auto engine = UniquePtr<Engine>::TryMake(allocator, allocator);
    REQUIRE(engine);
    REQUIRE(engine.Value()->Initialize(config));
    CHECK(holderProbe.calls == 1);
    CHECK(holderProbe.asked == ObjectTypeIdOf<GameDirector>());

    // 올리지 못하면 Director를 만들지 않고 World도 열지 않는다.
    holderProbe.failure = ErrorCode::DependencyFailed;
    MapDesc map;
    map.name = "Second";
    auto opened = client.Value()->WithInstance(
        [&map](GameInstance& instance) noexcept { return instance.OpenWorld(map); });
    CHECK(!opened && opened.Error() == ErrorCode::DependencyFailed);
    CHECK(holderProbe.calls == 2);
    CHECK(engine.Value()->WorldCount() == 0);

    // 편집 World는 Director가 없으므로 묻지 않는다.
    holderProbe.failure = ErrorCode::None;
    map.kind = WorldKind::Editor;
    CHECK(client.Value()->WithInstance(
        [&map](GameInstance& instance) noexcept { return instance.OpenWorld(map); }));
    CHECK(holderProbe.calls == 2);
    CHECK(engine.Value()->Shutdown().IsOk());
}

} // namespace director_assets_tests_file
