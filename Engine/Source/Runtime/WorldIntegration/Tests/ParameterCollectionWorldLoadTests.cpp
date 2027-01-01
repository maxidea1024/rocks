#include "ParameterCollectionWorldRig.h"

// 파라미터 컬렉션 World 값이 에셋 읽기를 기다리고, 실패하고, 다시 저장한 판을 따라가는 시험이다
// (Docs/Design/MaterialSystem 9.8절).
namespace rocks::collection_world_test {

namespace parameter_collection_world_load_tests_file {

namespace {

using Kind = ParameterCollectionChangeKind;
using State = ParameterCollectionState;

constexpr usize WeatherScalars = 3;
constexpr usize WeatherVectors = 1;
constexpr usize StormScalars = 4;
constexpr usize StormVectors = 2;

// 표준 묶음으로 World 하나를 시작한 장면이다. 아무 에셋도 상주하지 않는다.
struct LoadScene {
    explicit LoadScene(bool refreshable = false) noexcept : rig(assets) {
        started = assets.CookStandard() && rig.Start(refreshable);
    }

    Name N(StringView text) noexcept {
        return assets.NameOf(text);
    }

    ParameterCollectionSubsystem& Values() noexcept {
        return *rig.Collections();
    }

    // 관찰자를 걸고 읽기를 끝낸다.
    bool UseAndSettle(AssetId collection) noexcept {
        return Values().AddObserver(collection, record.Observer()).IsOk() &&
               Values().Use(collection).IsOk() && rig.Settle();
    }

    CollectionLogs logs;
    CollectionAssets assets;
    CollectionWorldRig rig;
    ChangeRecord record;
    bool started = false;
};

// Weather만 고친 판이다. Fog의 기본값이 fog이고, keepsWind가 거짓이면 Wind 자리에 Gust가 있으며,
// Tint는 isTintScalar면 scalar다.
bool CookWeather(CollectionAssets& out, float fog, bool keepsWind = true,
                 bool isTintScalar = false) noexcept {
    return out.ready && out.Add(WeatherId) && out.Scalar(WeatherId, "Fog", fog) &&
           out.Scalar(WeatherId, keepsWind ? "Wind" : "Gust", WeatherWind) &&
           out.Scalar(WeatherId, "Shared", WeatherShared) &&
           (isTintScalar ? out.Scalar(WeatherId, "Tint", 0.0f)
                         : out.Vector(WeatherId, "Tint", WeatherTint)) &&
           out.Cook();
}

} // namespace

// 읽는 동안 정한 값은 읽은 뒤에 들어간다. 없는 이름과 다른 종류는 Warning을 남기고 버린다.
TEST(ParameterCollectionLoad_KeepsValuesSetWhileLoading) {
    LoadScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.AddObserver(Storm, scene.record.Observer()));
    CHECK(values.State(Storm) == State::Unused);
    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.1f));
    CHECK(values.State(Storm) == State::Loading);
    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.2f));
    REQUIRE(values.SetVector(Storm, scene.N("Glow"), WeatherTint));
    REQUIRE(values.SetScalar(Storm, scene.N("Snow"), 1.0f));
    REQUIRE(values.SetVector(Storm, scene.N("Rain"), WeatherTint));
    CHECK(FailedWith(values.SetScalar(Storm, Name(), 1.0f), ErrorCode::InvalidArgument));
    CHECK(FailedWith(values.GetScalar(Storm, scene.N("Fog")), ErrorCode::NotReady));
    const auto state = values.Use(Storm);
    CHECK(state && state.Value() == State::Loading);
    CHECK(scene.record.TookNone());

    REQUIRE(scene.rig.Settle());
    CHECK(values.State(Storm) == State::Ready);
    CHECK(scene.record.TookOne(Kind::Ready, StormScalars, StormVectors));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Fog")), 0.2f));
    CHECK(IsVector(values.GetVector(Storm, scene.N("Glow")), WeatherTint));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Rain")), StormRain));
    CHECK(scene.logs.Took(2, 0));
}

TEST(ParameterCollectionLoad_ResetForgetsValuesSetWhileLoading) {
    LoadScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.1f));
    REQUIRE(values.ResetValues(Storm));
    REQUIRE(scene.rig.Settle());
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Fog")), StormFog));
}

// 상주한 에셋이면 첫 Use나 첫 Set 안에서 끝나고, Ready 하나만 알린다.
TEST(ParameterCollectionLoad_ResidentAssetIsReadyAtOnce) {
    LoadScene scene;
    REQUIRE(scene.started);
    LoadTicket ticket;
    REQUIRE(scene.rig.MakeResident(StormId, ticket));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.AddObserver(Storm, scene.record.Observer()));
    REQUIRE(values.SetScalar(Storm, scene.N("Fog"), 0.1f));
    CHECK(scene.record.TookOne(Kind::Ready, StormScalars, StormVectors));
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Fog")), 0.1f));

    // 처음부터 없는 이름을 가려도 컬렉션은 쓸 수 있게 된다.
    ChangeRecord weather;
    REQUIRE(values.AddObserver(Weather, weather.Observer()));
    CHECK(FailedWith(values.SetScalar(Weather, scene.N("Snow"), 1.0f), ErrorCode::NotFound));
    CHECK(values.State(Weather) == State::Ready);
    CHECK(weather.TookOne(Kind::Ready, WeatherScalars, WeatherVectors));
    REQUIRE(values.Use(Weather));
    CHECK(weather.TookNone() && scene.logs.Took(0, 0));

    // 값은 요청한 쪽이 놓아도 남는다.
    ticket = LoadTicket();
    REQUIRE(scene.rig.Settle());
    CHECK(IsScalar(values.GetScalar(Storm, scene.N("Fog")), 0.1f));
}

TEST(ParameterCollectionLoad_FirstUseOfAResidentAsset) {
    LoadScene scene;
    REQUIRE(scene.started);
    LoadTicket ticket;
    REQUIRE(scene.rig.MakeResident(StormId, ticket));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.AddObserver(Storm, scene.record.Observer()));
    const auto state = values.Use(Storm);
    CHECK(state && state.Value() == State::Ready);
    CHECK(scene.record.TookOne(Kind::Ready, StormScalars, StormVectors));
    REQUIRE(values.Use(Storm));
    CHECK(scene.record.TookNone());
}

// 읽지 못하면 한 번만 알린다. 정한 값은 남아 있다가 다시 읽었을 때 들어간다.
TEST(ParameterCollectionLoad_FailureIsToldOnceAndRetried) {
    LoadScene scene;
    REQUIRE(scene.started);
    REQUIRE(scene.rig.SetFileError(scene.assets, WeatherId, ErrorCode::IoError));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.SetScalar(Weather, scene.N("Wind"), 3.0f));
    REQUIRE(scene.UseAndSettle(Weather));
    CHECK(values.State(Weather) == State::Failed);
    CHECK(scene.record.TookOne(Kind::Failed, 0, 0) && scene.logs.Took(0, 1));
    const auto read = values.GetScalar(Weather, scene.N("Wind"));
    const auto write = values.SetScalar(Weather, scene.N("Wind"), 4.0f);
    REQUIRE(!read && !write);
    CHECK(read.Error() == write.Error() && read.Error() != ErrorCode::NotReady);

    REQUIRE(values.Use(Weather));
    CHECK(values.State(Weather) == State::Loading);
    REQUIRE(scene.rig.Settle());
    CHECK(values.State(Weather) == State::Failed);
    CHECK(scene.record.TookNone() && scene.logs.Took(0, 0));

    REQUIRE(scene.rig.SetFileError(scene.assets, WeatherId, ErrorCode::None));
    REQUIRE(values.Use(Weather));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.record.TookOne(Kind::Ready, WeatherScalars, WeatherVectors));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Wind")), 3.0f));
}

// 없는 에셋과 컬렉션이 아닌 에셋은 Failed다. 상주한 에셋의 종류도 본다.
TEST(ParameterCollectionLoad_RejectsMissingAndWrongAssets) {
    LoadScene scene;
    REQUIRE(scene.started);
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.AddObserver(Missing, scene.record.Observer()));
    CHECK(FailedWith(values.Use(Missing), ErrorCode::NotFound));
    CHECK(values.State(Missing) == State::Failed);
    CHECK(scene.record.TookOne(Kind::Failed, 0, 0) && scene.logs.Took(0, 1));

    LoadTicket ticket;
    REQUIRE(scene.rig.MakeResident(WrongTypeId, ticket));
    CHECK(FailedWith(values.Use(WrongType), ErrorCode::TypeMismatch));
    CHECK(values.State(WrongType) == State::Failed && scene.logs.Took(0, 1));
    CHECK(FailedWith(values.SetScalar(WrongType, scene.N("Fog"), 1.0f), ErrorCode::TypeMismatch));
}

TEST(ParameterCollectionLoad_NeedsAnAssetManager) {
    LoadScene scene;
    REQUIRE(scene.started);
    REQUIRE(scene.rig.StartWorld(1, WorldKind::Game, false));
    ParameterCollectionSubsystem& values = *scene.rig.Collections(1);
    CHECK(FailedWith(values.Use(Storm), ErrorCode::Unsupported));
    CHECK(FailedWith(values.SetScalar(Storm, scene.N("Fog"), 1.0f), ErrorCode::Unsupported));
    CHECK(values.State(Storm) == State::Unused);
    // 관찰자는 미리 걸 수 있다.
    REQUIRE(values.AddObserver(Storm, scene.record.Observer()));
    REQUIRE(values.BindManager(*scene.rig.manager));
    REQUIRE(values.BindManager(*scene.rig.manager));
    REQUIRE(values.Use(Storm));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.record.TookOne(Kind::Ready, StormScalars, StormVectors));
}

// 읽는 중에 World가 끝나면 뒤에 온 통지는 아무 일도 하지 않는다.
TEST(ParameterCollectionLoad_WorldEndsWhileLoading) {
    LoadScene scene;
    REQUIRE(scene.started);
    REQUIRE(scene.Values().AddObserver(Storm, scene.record.Observer()));
    REQUIRE(scene.Values().Use(Storm));
    scene.rig.CloseWorld(0);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.record.TookNone() && scene.logs.Took(0, 0));
}

// 정리한 뒤의 호출은 ShuttingDown이다.
TEST(ParameterCollectionLoad_RefusesAfterDeinitialize) {
    LoadScene scene;
    REQUIRE(scene.started);
    REQUIRE(scene.UseAndSettle(Storm));
    ParameterCollectionSubsystem& values = scene.Values();
    values.Deinitialize(*scene.rig.worlds[0]);
    CHECK(FailedWith(values.Use(Storm), ErrorCode::ShuttingDown));
    CHECK(FailedWith(values.SetScalar(Storm, scene.N("Fog"), 1.0f), ErrorCode::ShuttingDown));
    CHECK(FailedWith(values.GetScalar(Storm, scene.N("Fog")), ErrorCode::ShuttingDown));
    CHECK(FailedWith(values.AddObserver(Storm, scene.record.Observer()), ErrorCode::ShuttingDown));
    CHECK(values.State(Storm) == State::Unused && values.ResetValues(Storm));
    values.RequestChangedCollections();
}

TEST(ParameterCollectionLoad_WorldKinds) {
    LoadScene scene;
    REQUIRE(scene.started);
    REQUIRE(scene.rig.StartWorld(1, WorldKind::Preview));
    CHECK(scene.rig.Collections(1) != nullptr);
    scene.rig.CloseWorld(1);
    REQUIRE(scene.rig.StartWorld(1, WorldKind::Editor));
    CHECK(scene.rig.Collections(1) != nullptr);
    scene.rig.CloseWorld(1);
    REQUIRE(scene.rig.StartWorld(1, WorldKind::Inactive));
    CHECK(scene.rig.Collections(1) == nullptr);
}

// 다시 저장하면 기본값이 바뀌고, World에서 바꾼 값은 이름으로 옮긴다.
TEST(ParameterCollectionRefresh_MovesWorldValuesByName) {
    CollectionAssets next;
    REQUIRE(CookWeather(next, 0.9f, false, true));
    LoadScene scene(true);
    REQUIRE(scene.started && scene.UseAndSettle(Weather));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.SetScalar(Weather, scene.N("Shared"), 4.0f));
    REQUIRE(values.SetScalar(Weather, scene.N("Wind"), 5.0f));
    REQUIRE(values.SetVector(Weather, scene.N("Tint"), StormTint));
    scene.record.count = 0;

    // 새 판을 읽는 동안은 옛 값을 쓴다.
    REQUIRE(scene.rig.Save(next, {WeatherId}));
    CHECK(scene.record.TookNone());
    values.RequestChangedCollections();
    CHECK(values.State(Weather) == State::Ready && scene.record.TookNone());
    REQUIRE(values.SetScalar(Weather, scene.N("Shared"), 6.0f));
    CHECK(scene.record.TookOne(Kind::Values, 1, 0));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.record.TookOne(Kind::Reloaded, 4, 0));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), 0.9f));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Shared")), 6.0f));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Gust")), WeatherWind));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Tint")), 0.0f));
    CHECK(FailedWith(values.GetScalar(Weather, scene.N("Wind")), ErrorCode::NotFound));
    // Wind는 없어졌고 Tint는 종류가 바뀌었다.
    CHECK(scene.logs.Took(2, 0));

    // 옮긴 값도 World 값이라 되돌릴 수 있다.
    REQUIRE(values.ResetValues(Weather));
    CHECK(scene.record.TookOne(Kind::Values, 1, 0));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Shared")), WeatherShared));
}

// 이름과 값이 그대로면 알리지 않고, 받아 둔 이름 목록도 그대로 유효하다.
TEST(ParameterCollectionRefresh_SilentWhenNothingChanged) {
    CollectionAssets next;
    REQUIRE(CookWeather(next, 0.9f));
    LoadScene scene(true);
    REQUIRE(scene.started && scene.UseAndSettle(Weather));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.SetScalar(Weather, scene.N("Fog"), 0.5f));
    const auto names = values.ScalarNames(Weather);
    REQUIRE(names);
    const uint64 version = values.Constants(Weather).Value().version;
    scene.record.count = 0;
    values.RequestChangedCollections();
    REQUIRE(scene.rig.Settle());
    CHECK(values.Constants(Weather).Value().version == version);

    // Fog의 기본값만 바뀌었는데 World가 그 값을 이미 덮었다.
    REQUIRE(scene.rig.Refresh(next, {WeatherId}));
    CHECK(scene.record.TookNone());
    CHECK(values.Constants(Weather).Value().version > version);
    CHECK(values.ScalarNames(Weather).Value().Data() == names.Value().Data());
    CHECK(names.Value()[0] == scene.N("Fog"));
    REQUIRE(values.ResetValues(Weather));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), 0.9f));
}

// 기본값과 같은 값을 정해도 World 값이다. 기본값이 바뀌어도 남는다.
TEST(ParameterCollectionRefresh_KeepsAValueEqualToTheDefault) {
    CollectionAssets next;
    REQUIRE(CookWeather(next, 0.9f));
    LoadScene scene(true);
    REQUIRE(scene.started && scene.UseAndSettle(Weather));
    ParameterCollectionSubsystem& values = scene.Values();
    scene.record.count = 0;
    REQUIRE(values.SetScalar(Weather, scene.N("Fog"), WeatherFog));
    REQUIRE(scene.rig.Refresh(next, {WeatherId}));
    CHECK(scene.record.TookNone());
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), WeatherFog));
    REQUIRE(values.ResetValues(Weather));
    CHECK(scene.record.TookOne(Kind::Values, 1, 0));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), 0.9f));
}

// base만 다시 저장해도 자식을 새로 펼친다.
TEST(ParameterCollectionRefresh_FollowsTheBase) {
    CollectionAssets next;
    REQUIRE(next.ready && next.Add(WeatherId) && next.Scalar(WeatherId, "Fog", WeatherFog) &&
            next.Scalar(WeatherId, "Wind", 8.0f) &&
            next.Scalar(WeatherId, "Shared", WeatherShared) &&
            next.Vector(WeatherId, "Tint", WeatherTint) && next.Cook());
    LoadScene scene(true);
    REQUIRE(scene.started && scene.UseAndSettle(Storm));
    scene.record.count = 0;
    REQUIRE(scene.rig.Refresh(next, {WeatherId}));
    CHECK(scene.record.TookOne(Kind::Reloaded, StormScalars, StormVectors));
    CHECK(IsScalar(scene.Values().GetScalar(Storm, scene.N("Wind")), 8.0f));
    CHECK(IsScalar(scene.Values().GetScalar(Storm, scene.N("Fog")), StormFog));
}

// 새 판을 읽지 못하면 옛 값을 쓰고, 고쳐 저장하면 따라간다.
TEST(ParameterCollectionRefresh_FailureKeepsTheCurrentVersion) {
    CollectionAssets broken;
    CollectionAssets repaired;
    REQUIRE(CookWeather(broken, 0.6f) && CookWeather(repaired, 0.8f));
    LoadScene scene(true);
    REQUIRE(scene.started && scene.UseAndSettle(Weather));
    ParameterCollectionSubsystem& values = scene.Values();
    scene.record.count = 0;
    REQUIRE(scene.rig.Save(broken, {WeatherId}));
    REQUIRE(scene.rig.SetFileError(broken, WeatherId, ErrorCode::IoError));
    values.RequestChangedCollections();
    REQUIRE(scene.rig.Settle());
    CHECK(values.State(Weather) == State::Ready && scene.record.TookNone());
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), WeatherFog));
    CHECK(scene.logs.Took(0, 1));
    // 바뀐 것이 없으면 다시 읽지 않는다.
    values.RequestChangedCollections();
    REQUIRE(scene.rig.Settle());
    CHECK(scene.logs.Took(0, 0));

    REQUIRE(scene.rig.Refresh(repaired, {WeatherId}));
    CHECK(scene.record.TookOne(Kind::Reloaded, WeatherScalars, WeatherVectors));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), 0.8f));
}

// 처음부터 읽지 못한 컬렉션도 고쳐 저장하면 정해 둔 값과 함께 살아난다.
TEST(ParameterCollectionRefresh_RevivesAFailedCollection) {
    CollectionAssets repaired;
    REQUIRE(CookWeather(repaired, 0.8f));
    LoadScene scene(true);
    REQUIRE(scene.started);
    REQUIRE(scene.rig.SetFileError(scene.assets, WeatherId, ErrorCode::IoError));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(values.SetScalar(Weather, scene.N("Wind"), 3.0f));
    REQUIRE(scene.UseAndSettle(Weather));
    CHECK(scene.record.TookOne(Kind::Failed, 0, 0));
    REQUIRE(scene.rig.Refresh(repaired, {WeatherId}));
    CHECK(scene.record.TookOne(Kind::Ready, WeatherScalars, WeatherVectors));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), 0.8f));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Wind")), 3.0f));
}

// 진행 중인 요청을 새 요청으로 바꾸면 옛 요청의 통지는 버린다.
TEST(ParameterCollectionRefresh_IgnoresAReplacedRequest) {
    CollectionAssets repaired;
    REQUIRE(CookWeather(repaired, 0.8f));
    LoadScene scene(true);
    REQUIRE(scene.started);
    REQUIRE(scene.rig.SetFileError(scene.assets, WeatherId, ErrorCode::IoError));
    ParameterCollectionSubsystem& values = scene.Values();
    REQUIRE(scene.UseAndSettle(Weather));
    CHECK(scene.record.TookOne(Kind::Failed, 0, 0) && scene.logs.Took(0, 1));

    REQUIRE(scene.rig.Save(repaired, {WeatherId}));
    values.RequestChangedCollections();
    REQUIRE(values.Use(Weather));
    REQUIRE(scene.rig.Settle());
    CHECK(values.State(Weather) == State::Ready);
    CHECK(scene.record.TookOne(Kind::Ready, WeatherScalars, WeatherVectors));
    CHECK(IsScalar(values.GetScalar(Weather, scene.N("Fog")), 0.8f) && scene.logs.Took(0, 0));
}

} // namespace parameter_collection_world_load_tests_file

} // namespace rocks::collection_world_test
