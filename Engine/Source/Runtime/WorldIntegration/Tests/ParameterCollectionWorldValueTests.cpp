#include "ParameterCollectionWorldRig.h"

#include <Core/Text/NamePool.h>
#include <Platform/Memory.h>

// 파라미터 컬렉션 World 값의 이름 찾기·바꾸기·알림 시험이다(Docs/Design/MaterialSystem 9.8절).
namespace rocks::collection_world_test {

namespace parameter_collection_world_value_tests_file {

namespace {

using Kind = ParameterCollectionChangeKind;
using State = ParameterCollectionState;

// Storm에는 이름이 다른 scalar 넷(Fog·Wind·Shared·Rain)과 vector 둘(Tint·Glow)이 있다.
constexpr usize StormScalars = 4;
constexpr usize StormVectors = 2;
constexpr uint32 QuietNaNBits = 0x7fc00000u;

// 표준 묶음을 읽어 둔 장면이다. 에셋은 상주하고 아직 아무도 쓰지 않았다.
struct ValueScene {
    ValueScene() noexcept : rig(assets) {
        started = assets.CookStandard() && rig.Start() && rig.StartWorld(1) &&
                  rig.MakeResident(StormId, storm) && rig.MakeResident(TwinsId, twins);
    }

    Name N(StringView text) noexcept {
        return assets.NameOf(text);
    }

    ParameterCollectionSubsystem& Values(usize world = 0) noexcept {
        return *rig.Collections(world);
    }

    CollectionLogs logs;
    CollectionAssets assets;
    CollectionWorldRig rig;
    LoadTicket storm;
    LoadTicket twins;
    bool started = false;
};

// 알림 안에서 다른 함수를 부르는 관찰자다. 처음 한 번만 한다.
struct ReentrantObserver {
    void Handle(const ParameterCollectionChange& change) noexcept {
        ++calls;
        if (calls != 1) {
            return;
        }

        const Name first = change.scalars.IsEmpty() ? Name() : change.scalars[0];
        // 안쪽 알림이 먼저 끝나고, 바깥 알림의 이름은 그대로다.
        CHECK(scene->Values().SetScalar(change.collection, scene->N("Wind"), 9.0f));
        CHECK(!change.scalars.IsEmpty() && change.scalars[0] == first);
        CHECK(scene->Values().Use(Twins));
        CHECK(scene->Values().State(Twins) == State::Ready);
        auto handle = scene->Values().AddObserver(change.collection, later.Observer());
        CHECK(handle);
        scene->Values().RemoveObserver(self);
    }

    ValueScene* scene = nullptr;
    ParameterCollectionObserverHandle self;
    ChangeRecord later;
    uint32 calls = 0;
};

} // namespace

// 기본값은 깊은 base부터 펼친 값이고, 이름이 겹치면 가까운 것이며, 자식이 덮은 기본값도 본다.
TEST(ParameterCollectionWorld_ReadsDefaults) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    auto state = values.Use(Storm);
    REQUIRE(state && state.Value() == State::Ready);
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Fog")), StormFog));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Wind")), WeatherWind));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Rain")), StormRain));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Shared")), StormShared));
    CHECK(IsVector(values.GetVector(Storm, scene.N("Tint")), StormTint));
    CHECK(IsVector(values.GetVector(Storm, scene.N("Glow")), StormGlow));

    const auto scalars = values.ScalarNames(Storm);
    REQUIRE(scalars && scalars.Value().Size() == StormScalars);
    CHECK(scalars.Value()[0] == scene.N("Fog") && scalars.Value()[1] == scene.N("Wind"));
    CHECK(scalars.Value()[2] == scene.N("Shared") && scalars.Value()[3] == scene.N("Rain"));
    const auto vectors = values.VectorNames(Storm);
    REQUIRE(vectors && vectors.Value().Size() == StormVectors);
    CHECK(vectors.Value()[0] == scene.N("Tint") && vectors.Value()[1] == scene.N("Glow"));

    // base 자신은 자기 기본값이다.
    REQUIRE(values.Use(Weather));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), WeatherFog));
    CHECK(IsVector(values.GetVector(Weather, scene.N("Tint")), WeatherTint));
    CHECK(scene.logs.Took(0, 0));
}

// 한 컬렉션 안에 이름이 겹치면 앞의 것을 읽고, 바꾸면 모두 바뀐다. 종류가 다르면 겹친 것이 아니다.
TEST(ParameterCollectionWorld_SameNamesInOneCollection) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.Use(Twins));
    const Name twin = scene.N("Twin");
    CHECK(IsScalar(values.GetScalar(Twins, twin), 1.0f));
    CHECK(IsVector(values.GetVector(Twins, twin), WeatherTint));
    CHECK(values.ScalarNames(Twins).Value().Size() == 1);
    REQUIRE(values.SetScalar(Twins, twin, 3.0f));
    const auto constants = values.Constants(Twins);
    REQUIRE(constants && constants.Value().vectors.Size() == 2);
    CHECK(constants.Value().vectors[0].x == 3.0f && constants.Value().vectors[0].y == 3.0f);
    CHECK(constants.Value().vectors[1].x == WeatherTint.r);
}

// 바꾸면 그 자리에서 이름 하나를 알린다. 이름이 같은 base의 값도 함께 바뀐다.
TEST(ParameterCollectionWorld_SetNotifiesTheName) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.Use(Storm));
    ChangeRecord record;
    const auto handle = values.AddObserver(Storm, record.Observer());
    REQUIRE(handle);
    const uint64 version = values.Constants(Storm).Value().version;

    REQUIRE(values.SetScalar(Storm, scene.N("Shared"), 11.0f));
    CHECK(record.rows[0].collection == Storm && record.rows[0].firstScalar == scene.N("Shared"));
    CHECK(record.TookOne(Kind::Values, 1, 0));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Shared")), 11.0f));
    const auto constants = values.Constants(Storm);
    REQUIRE(constants && constants.Value().vectors.Size() == 4);
    // [Fog, Wind, Shared][Tint][Rain, Shared][Glow]다.
    CHECK(constants.Value().vectors[0].z == 11.0f && constants.Value().vectors[2].y == 11.0f);
    CHECK(constants.Value().vectors[2].x == StormRain);
    CHECK(constants.Value().version > version);

    const LinearColor color(2.0f, 3.0f, 4.0f, 5.0f);
    REQUIRE(values.SetVector(Storm, scene.N("Tint"), color));
    CHECK(record.rows[0].firstVector == scene.N("Tint"));
    CHECK(record.TookOne(Kind::Values, 0, 1));
    CHECK(IsVector(values.GetVector(Storm, scene.N("Tint")), color));

    values.RemoveObserver(handle.Value());
    values.RemoveObserver(handle.Value());
    values.RemoveObserver(ParameterCollectionObserverHandle{});
    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.0f));
    CHECK(record.TookNone());
}

// 비트까지 같으면 알리지 않는다. 기본값과 같은 첫 값도 그렇다.
TEST(ParameterCollectionWorld_SameValueIsSilent) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.Use(Storm));
    ChangeRecord record;
    REQUIRE(values.AddObserver(Storm, record.Observer()));
    const uint64 version = values.Constants(Storm).Value().version;
    REQUIRE(values.SetScalar(Storm, scene.N("Wind"), WeatherWind));
    REQUIRE(values.SetVector(Storm, scene.N("Glow"), StormGlow));
    CHECK(record.TookNone() && values.Constants(Storm).Value().version == version);

    const float nan = platform::BitCast<float>(QuietNaNBits);
    REQUIRE(values.SetScalar(Storm, scene.N("Wind"), nan));
    CHECK(record.TookOne(Kind::Values, 1, 0));
    REQUIRE(values.SetScalar(Storm, scene.N("Wind"), nan));
    CHECK(record.TookNone());
    // +0과 −0은 다른 값이다.
    REQUIRE(values.SetScalar(Storm, scene.N("Wind"), 0.0f));
    CHECK(record.TookOne(Kind::Values, 1, 0));
    REQUIRE(values.SetScalar(Storm, scene.N("Wind"), -0.0f));
    CHECK(record.TookOne(Kind::Values, 1, 0));
}

// 이름이 겹치는 base의 값만 바뀌면 읽는 값이 그대로라 알리지 않지만, 렌더가 읽는 판은 오른다.
TEST(ParameterCollectionWorld_HiddenBaseValueRaisesTheVersion) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.Use(Storm));
    ChangeRecord record;
    REQUIRE(values.AddObserver(Storm, record.Observer()));
    const auto initial = values.Constants(Storm);
    REQUIRE(initial && initial.Value().vectors[0].z == WeatherShared);
    const uint64 initialVersion = initial.Value().version;

    REQUIRE(values.SetScalar(Storm, scene.N("Shared"), StormShared));
    const auto assigned = values.Constants(Storm);
    REQUIRE(assigned);
    const uint64 assignedVersion = assigned.Value().version;
    CHECK(record.TookNone() && assignedVersion > initialVersion);
    CHECK(assigned.Value().vectors[0].z == StormShared);

    REQUIRE(values.ResetValues(Storm));
    const auto restored = values.Constants(Storm);
    REQUIRE(restored);
    CHECK(record.TookNone() && restored.Value().version > assignedVersion);
    CHECK(restored.Value().vectors[0].z == WeatherShared);
}

// 되돌리면 달라진 이름만 한 번에 알린다. 덮은 기본값으로 돌아간다.
TEST(ParameterCollectionWorld_ResetRestoresDefaults) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    CHECK(values.ResetValues(Storm) && values.State(Storm) == State::Unused);
    REQUIRE(values.Use(Storm));
    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.1f));
    REQUIRE(values.SetScalar(Storm, scene.N("Shared"), 0.2f));
    REQUIRE(values.SetScalar(Storm, scene.N("Wind"), WeatherWind));
    REQUIRE(values.SetVector(Storm, scene.N("Glow"), LinearColor(0.0f, 1.0f, 0.0f, 1.0f)));
    ChangeRecord record;
    REQUIRE(values.AddObserver(Storm, record.Observer()));
    REQUIRE(values.ResetValues(Storm));
    CHECK(record.TookOne(Kind::Values, 2, 1));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Fog")), StormFog));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Shared")), StormShared));
    CHECK(IsVector(values.GetVector(Storm, scene.N("Glow")), StormGlow));
    // 이름이 같은 base의 파라미터는 자기 기본값으로 돌아간다.
    CHECK(values.Constants(Storm).Value().vectors[0].z == WeatherShared);
    REQUIRE(values.ResetValues(Storm));
    CHECK(record.TookNone());
}

// World마다 값이 따로다. 자식과 base도 서로 다른 컬렉션이다.
TEST(ParameterCollectionWorld_WorldsAreSeparate) {
    ValueScene scene;
    REQUIRE(scene.started);
    REQUIRE(scene.Values(0).Use(Storm) && scene.Values(1).Use(Storm));
    REQUIRE(scene.Values(0).Use(Weather));
    const Name fog = scene.N("Fog");
    REQUIRE(scene.Values(0).SetScalar(Storm, fog, 0.1f));
    CHECK(IsScalar(scene.Values(1).GetScalar(Storm, fog), StormFog));
    CHECK(IsScalar(scene.Values(0).GetScalar(Weather, fog), WeatherFog));
    scene.rig.CloseWorld(0);
    CHECK(IsScalar(scene.Values(1).GetScalar(Storm, fog), StormFog));
}

TEST(ParameterCollectionWorld_RejectsBadArguments) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    const Name fog = scene.N("Fog");
    const LinearColor color;
    CHECK(FailedWith(values.Use(AssetId{}), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.SetScalar(AssetId{}, fog, 1.0f), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.GetScalar(AssetId{}, fog), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.ResetValues(AssetId{}), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.AddObserver(AssetId{}, ChangeRecord().Observer()),
                     ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.AddObserver(Storm, ParameterCollectionObserver()),
                     ErrorCode::InvalidArgument));

    // 이름이 틀린 Set은 읽기도 시작하지 않는다.
    NamePool other(scene.assets.env.allocator);
    REQUIRE(other.Initialize());
    const auto foreign = other.TryIntern("Fog");
    REQUIRE(foreign);
    CHECK(FailedWith(values.SetScalar(Storm, Name(), 1.0f), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.SetScalar(Storm, foreign.Value(), 1.0f), ErrorCode::WrongContext));
    CHECK(values.State(Storm) == State::Unused);
    CHECK(FailedWith(values.GetScalar(Storm, fog), ErrorCode::NotReady));
    CHECK(FailedWith(values.ScalarNames(Storm), ErrorCode::NotReady));
    CHECK(FailedWith(values.Constants(Storm), ErrorCode::NotReady));
    CHECK(values.State(Storm) == State::Unused);

    REQUIRE(values.Use(Storm));
    const uint64 version = values.Constants(Storm).Value().version;
    CHECK(FailedWith(values.GetScalar(Storm, Name()), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.GetScalar(Storm, foreign.Value()), ErrorCode::WrongContext));
    CHECK(FailedWith(values.GetScalar(Storm, scene.N("Snow")), ErrorCode::NotFound));
    CHECK(FailedWith(values.GetScalar(Storm, scene.N("Tint")), ErrorCode::TypeMismatch));
    CHECK(FailedWith(values.GetVector(Storm, fog), ErrorCode::TypeMismatch));
    CHECK(FailedWith(values.SetScalar(Storm, scene.N("Snow"), 1.0f), ErrorCode::NotFound));
    CHECK(FailedWith(values.SetVector(Storm, fog, color), ErrorCode::TypeMismatch));
    CHECK(FailedWith(values.SetScalar(Storm, foreign.Value(), 1.0f), ErrorCode::WrongContext));
    CHECK(values.Constants(Storm).Value().version == version);
    CHECK(other.Shutdown());
}

// 알림 안에서 값을 바꾸고, 다른 컬렉션을 쓰고, 관찰자를 더하고, 자기 자신을 뺀다.
TEST(ParameterCollectionWorld_ObserversMayCallBack) {
    ValueScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.Use(Storm));
    ReentrantObserver observer;
    observer.scene = &scene;
    auto handle = values.AddObserver(
        Storm, ParameterCollectionObserver::CreateRaw(&observer, &ReentrantObserver::Handle));
    REQUIRE(handle);
    observer.self = handle.Value();
    ChangeRecord after;
    REQUIRE(values.AddObserver(Storm, after.Observer()));

    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.5f));
    // 바깥(Fog)과 안쪽(Wind) 두 번이고, 뒤의 관찰자는 안쪽을 먼저 받는다.
    CHECK(observer.calls == 2 && after.count == 2);
    CHECK(after.rows[0].firstScalar == scene.N("Wind"));
    CHECK(after.rows[1].firstScalar == scene.N("Fog"));
    CHECK(observer.later.TookNone());
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Wind")), 9.0f));

    REQUIRE(values.SetScalar(Storm, scene.N("Rain"), 1.0f));
    CHECK(observer.calls == 2 && observer.later.TookOne(Kind::Values, 1, 0));
}

} // namespace parameter_collection_world_value_tests_file

} // namespace rocks::collection_world_test
