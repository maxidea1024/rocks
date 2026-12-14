#include <Base/InitializerList.h>

#include <Core/Math/Float16.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// PU2 매개변수 저장소 시험이다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.3·5.8.2·5.8.4절):
// 추가·제거·중복, 타입별 Set·Get 왕복, NotFound·TypeMismatch(값 불변), User redirection, 결합
// 사슬 전파·표지 없는 Tick, layout 변경 뒤 재결합, 소멸 뒤 결합 정리, position tile.
namespace plume_parameter_store_tests_file {

using namespace rocks;

namespace {

ObjectHandle MakeHandle(uint32 slot) noexcept {
    ObjectHandle handle;
    handle.registry = 1;
    handle.slot = slot;
    handle.generation = 1;
    return handle;
}

float FloatAt(const PlumeParameterStore& store, StringView name, uint32 component) noexcept {
    auto index = store.FindIndex(name);
    if (!index) {
        return -12345.0f;
    }

    float value = 0.0f;
    platform::MemoryCopy(&value, store.ValueAt(index.Value()).Data() + component * sizeof(float),
                         sizeof(value));
    return value;
}

} // namespace

TEST(Plume_StoreAddRemoveAndDuplicates) {
    PlumeParameterStore store;
    CHECK(store.LayoutVersion() == 0);
    auto rate = store.AddParameter("Emitter.SpawnRate", PlumeTypes::Float);
    REQUIRE(static_cast<bool>(rate));
    CHECK(rate.Value() == 0);
    CHECK(store.LayoutVersion() == 1);
    CHECK(store.AddParameter("emitter.spawnrate", PlumeTypes::Int).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(store.AddParameter("", PlumeTypes::Float).Error() == ErrorCode::InvalidArgument);
    CHECK(store.AddParameter("Map", PlumeTypes::ParameterMap).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(store.AddParameter("Unknown", PlumeTypeId{PlumeTypes::FirstUserId + 4000}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(store.AddParameter("Nothing", PlumeTypeId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(store.LayoutVersion() == 1);

    REQUIRE(static_cast<bool>(store.AddParameter("A", PlumeTypes::Half)));
    REQUIRE(static_cast<bool>(store.AddParameter("B", PlumeTypes::Double)));
    REQUIRE(static_cast<bool>(store.AddParameter("Mesh", PlumeTypes::StaticMesh)));
    REQUIRE(static_cast<bool>(store.AddParameter("C", PlumeTypes::Vec3)));
    REQUIRE(static_cast<bool>(store.AddParameter("Port", PlumeTypes::DataPort)));
    REQUIRE(static_cast<bool>(store.AddParameter("Texture", PlumeTypes::Texture)));
    CHECK(store.Count() == 7);
    CHECK(store.TypeAt(4) == PlumeTypes::Vec3);
    CHECK(store.NameAt(4) == StringView("C"));
    // 새 값은 0, 객체·포트는 빈 handle이다.
    CHECK(store.GetDouble("B").Value() == 0.0);
    CHECK(store.GetObject("Mesh").Value().IsNull());
    CHECK(store.ValueAt(3).IsEmpty());

    REQUIRE(static_cast<bool>(store.SetFloat("Emitter.SpawnRate", 12.5f)));
    REQUIRE(static_cast<bool>(store.SetHalf("A", 1.5f)));
    REQUIRE(static_cast<bool>(store.SetDouble("B", 1e300)));
    REQUIRE(static_cast<bool>(store.SetObject("Mesh", MakeHandle(3))));
    REQUIRE(static_cast<bool>(store.SetVec3("C", Vec3(1.0f, 2.0f, 3.0f))));
    REQUIRE(static_cast<bool>(store.SetPort("Port", MakeHandle(4))));
    REQUIRE(static_cast<bool>(store.SetObject("Texture", MakeHandle(5))));

    // 지우면 뒤 값·slot이 앞으로 당겨지고 값은 그대로다.
    REQUIRE(static_cast<bool>(store.RemoveParameter("A")));
    REQUIRE(static_cast<bool>(store.RemoveParameter("MESH")));
    CHECK(store.LayoutVersion() == 9);
    CHECK(store.RemoveParameter("A").Error() == ErrorCode::NotFound);
    CHECK(store.Count() == 5);
    CHECK(store.GetFloat("Emitter.SpawnRate").Value() == 12.5f);
    CHECK(store.GetDouble("B").Value() == 1e300);
    CHECK(store.GetVec3("C").Value() == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(store.GetPort("Port").Value() == MakeHandle(4));
    CHECK(store.GetObject("Texture").Value() == MakeHandle(5));
    CHECK(store.FindIndex("Mesh").Error() == ErrorCode::NotFound);
    // 지운 이름은 다른 타입으로 다시 더할 수 있다.
    REQUIRE(static_cast<bool>(store.AddParameter("A", PlumeTypes::Matrix)));
    CHECK(store.GetVec3("C").Value() == Vec3(1.0f, 2.0f, 3.0f));
}

TEST(Plume_StoreTypedRoundTrips) {
    PlumeParameterStore store;
    const PlumeEnumValue kinds[] = {{"Zero", 0}, {"Nine", 9}};
    auto kind = PlumeTypeRegistry::RegisterEnum("PlumeStoreTestKind", kinds);
    REQUIRE(static_cast<bool>(kind));
    const PlumeStructMember members[] = {{"Amount", PlumeTypes::Float}, {"Count", PlumeTypes::Int}};
    auto pair = PlumeTypeRegistry::RegisterStruct("PlumeStoreTestPair", members);
    REQUIRE(static_cast<bool>(pair));
    const struct {
        const char* name;
        PlumeTypeId type;
    } parameters[] = {
        {"F", PlumeTypes::Float},    {"H", PlumeTypes::Half},      {"I", PlumeTypes::Int},
        {"Flag", PlumeTypes::Bool},  {"V2", PlumeTypes::Vec2},     {"V3", PlumeTypes::Vec3},
        {"V4", PlumeTypes::Vec4},    {"Tint", PlumeTypes::Color},  {"Q", PlumeTypes::Quat},
        {"M", PlumeTypes::Matrix},   {"P", PlumeTypes::Position},  {"D", PlumeTypes::Double},
        {"Obj", PlumeTypes::Object}, {"DP", PlumeTypes::DataPort}, {"Kind", kind.Value()},
        {"Pair", pair.Value()},      {"Id", PlumeTypes::Id},
    };
    for (const auto& parameter : parameters) {
        REQUIRE(static_cast<bool>(store.AddParameter(parameter.name, parameter.type)));
    }

    Mat4 matrix;
    for (int32 index = 0; index < 16; ++index) {
        matrix.m[index] = static_cast<float>(index) * 0.5f - 3.0f;
    }

    Quat rotation;
    rotation.x = 0.1f;
    rotation.y = -0.2f;
    rotation.z = 0.3f;
    rotation.w = 0.9f;
    REQUIRE(static_cast<bool>(store.SetFloat("F", -2.25f)));
    REQUIRE(static_cast<bool>(store.SetHalf("H", 0.333f)));
    REQUIRE(static_cast<bool>(store.SetInt("I", -77)));
    REQUIRE(static_cast<bool>(store.SetBool("Flag", true)));
    REQUIRE(static_cast<bool>(store.SetVec2("V2", Vec2(1.0f, -1.0f))));
    REQUIRE(static_cast<bool>(store.SetVec3("V3", Vec3(4.0f, 5.0f, 6.0f))));
    REQUIRE(static_cast<bool>(store.SetVec4("V4", Vec4(7.0f, 8.0f, 9.0f, 10.0f))));
    REQUIRE(static_cast<bool>(store.SetColor("Tint", LinearColor(0.25f, 0.5f, 0.75f, 1.0f))));
    REQUIRE(static_cast<bool>(store.SetQuat("Q", rotation)));
    REQUIRE(static_cast<bool>(store.SetMatrix("M", matrix)));
    REQUIRE(static_cast<bool>(store.SetPosition("P", Vec3d(100.5, -200.25, 3.0))));
    REQUIRE(static_cast<bool>(store.SetDouble("D", -0.1)));
    REQUIRE(static_cast<bool>(store.SetObject("Obj", MakeHandle(7))));
    REQUIRE(static_cast<bool>(store.SetPort("DP", MakeHandle(8))));
    const int32 nine = 9;
    REQUIRE(static_cast<bool>(store.SetValue(
        "Kind", kind.Value(), Span<const uint8>(reinterpret_cast<const uint8*>(&nine), 4))));
    const uint8 pairBytes[8] = {0, 0, 0x80, 0x3F, 5, 0, 0, 0}; // 1.0f, 5
    REQUIRE(static_cast<bool>(store.SetValue("Pair", pair.Value(), pairBytes)));
    const int32 idValue[2] = {42, 3};
    REQUIRE(static_cast<bool>(store.SetValue(
        "Id", PlumeTypes::Id, Span<const uint8>(reinterpret_cast<const uint8*>(idValue), 8))));

    CHECK(store.GetFloat("F").Value() == -2.25f);
    CHECK(store.GetHalf("H").Value() == Float16::FromFloat(0.333f).ToFloat());
    CHECK(store.GetInt("I").Value() == -77);
    CHECK(store.GetBool("Flag").Value());
    int32 flagBits = 0;
    platform::MemoryCopy(&flagBits, store.ValueAt(3).Data(), 4);
    CHECK(flagBits == -1); // 참은 모든 비트
    REQUIRE(static_cast<bool>(store.SetBool("Flag", false)));
    CHECK(!store.GetBool("Flag").Value());
    CHECK(store.GetVec2("V2").Value() == Vec2(1.0f, -1.0f));
    CHECK(store.GetVec3("V3").Value() == Vec3(4.0f, 5.0f, 6.0f));
    CHECK(store.GetVec4("V4").Value() == Vec4(7.0f, 8.0f, 9.0f, 10.0f));
    CHECK(store.GetColor("Tint").Value() == LinearColor(0.25f, 0.5f, 0.75f, 1.0f));
    const Quat readRotation = store.GetQuat("Q").Value();
    CHECK(readRotation.x == 0.1f && readRotation.y == -0.2f && readRotation.z == 0.3f &&
          readRotation.w == 0.9f);
    const Mat4 readMatrix = store.GetMatrix("M").Value();
    CHECK(platform::MemoryEquals(readMatrix.m, matrix.m, sizeof(matrix.m)));
    CHECK(store.GetPosition("P").Value() == Vec3d(100.5, -200.25, 3.0));
    CHECK(FloatAt(store, "P", 1) == -200.25f);
    CHECK(store.GetDouble("D").Value() == -0.1);
    CHECK(store.GetObject("Obj").Value() == MakeHandle(7));
    CHECK(store.GetPort("DP").Value() == MakeHandle(8));
    uint8 readPair[8] = {};
    REQUIRE(static_cast<bool>(store.GetValue("Pair", pair.Value(), readPair)));
    CHECK(platform::MemoryEquals(readPair, pairBytes, 8));
    int32 readKind = 0;
    REQUIRE(static_cast<bool>(
        store.GetValue("Kind", kind.Value(), Span<uint8>(reinterpret_cast<uint8*>(&readKind), 4))));
    CHECK(readKind == 9);

    // index 쓰기는 값 타입만 된다.
    auto floatIndex = store.FindIndex("F");
    REQUIRE(static_cast<bool>(floatIndex));
    const float replaced = 8.0f;
    REQUIRE(static_cast<bool>(store.SetValueAt(
        floatIndex.Value(), Span<const uint8>(reinterpret_cast<const uint8*>(&replaced), 4))));
    CHECK(store.GetFloat("F").Value() == 8.0f);
    CHECK(store.SetValueAt(floatIndex.Value(), Span<const uint8>(pairBytes, 8)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(store.SetValueAt(store.FindIndex("P").Value(), Span<const uint8>(pairBytes, 8)).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(store.SetValueAt(store.FindIndex("Obj").Value(), Span<const uint8>()).Error() ==
          ErrorCode::TypeMismatch);
}

TEST(Plume_StoreRejectsUnknownAndMismatchedWithoutChanging) {
    PlumeParameterStore store;
    REQUIRE(static_cast<bool>(store.AddParameter("Rate", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(store.AddParameter("Where", PlumeTypes::Position)));
    REQUIRE(static_cast<bool>(store.AddParameter("Mesh", PlumeTypes::StaticMesh)));
    REQUIRE(static_cast<bool>(store.SetFloat("Rate", 3.0f)));
    store.Tick();
    CHECK(!store.ValuesDirty());

    CHECK(store.SetFloat("Missing", 1.0f).Error() == ErrorCode::NotFound);
    CHECK(store.SetInt("Rate", 1).Error() == ErrorCode::TypeMismatch);
    CHECK(store.SetVec3("Rate", Vec3()).Error() == ErrorCode::TypeMismatch);
    CHECK(store.SetHalf("Rate", 1.0f).Error() == ErrorCode::TypeMismatch);
    // position은 SetPosition만, 객체는 SetObject만 된다.
    CHECK(store.SetVec3("Where", Vec3()).Error() == ErrorCode::TypeMismatch);
    CHECK(store.SetValue("Where", PlumeTypes::Position, Span<const uint8>()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(store.SetPort("Mesh", MakeHandle(1)).Error() == ErrorCode::TypeMismatch);
    CHECK(store.SetObject("Rate", MakeHandle(1)).Error() == ErrorCode::TypeMismatch);
    const uint8 wrongSize[3] = {};
    CHECK(store.SetValue("Rate", PlumeTypes::Float, wrongSize).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(store.GetInt("Rate").Error() == ErrorCode::TypeMismatch);
    CHECK(store.GetFloat("Missing").Error() == ErrorCode::NotFound);
    CHECK(store.GetObject("Rate").Error() == ErrorCode::TypeMismatch);
    CHECK(store.GetPosition("Rate").Error() == ErrorCode::TypeMismatch);

    CHECK(store.GetFloat("Rate").Value() == 3.0f);
    CHECK(store.GetObject("Mesh").Value().IsNull());
    CHECK(!store.ValuesDirty());
    CHECK(!store.ObjectsDirty());
    CHECK(!store.PortsDirty());
    CHECK(!store.PositionsDirty());
}

TEST(Plume_StoreUserRedirection) {
    PlumeParameterStore user({.userRedirection = true});
    PlumeParameterStore plain;
    REQUIRE(static_cast<bool>(user.AddParameter("User.Rate", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(plain.AddParameter("User.Rate", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(user.SetFloat("Rate", 30.0f)));
    CHECK(user.GetFloat("User.Rate").Value() == 30.0f);
    REQUIRE(static_cast<bool>(user.SetFloat("user.RATE", 31.0f)));
    CHECK(user.GetFloat("rate").Value() == 31.0f);
    CHECK(user.FindIndex("Rate").Value() == 0);
    CHECK(user.SetFloat("Ra", 1.0f).Error() == ErrorCode::NotFound);
    CHECK(user.SetFloat("User.User.Rate", 1.0f).Error() == ErrorCode::NotFound);
    CHECK(plain.SetFloat("Rate", 1.0f).Error() == ErrorCode::NotFound);
    CHECK(plain.GetFloat("User.Rate").Value() == 0.0f);
}

TEST(Plume_StoreBindingChainPropagatesInOneTickPass) {
    PlumeParameterStore user({.userRedirection = true});
    PlumeParameterStore system;
    PlumeParameterStore emitter;
    for (PlumeParameterStore* store : {&user, &system, &emitter}) {
        REQUIRE(static_cast<bool>(store->AddParameter("User.Rate", PlumeTypes::Float)));
        REQUIRE(static_cast<bool>(store->AddParameter("User.Mesh", PlumeTypes::StaticMesh)));
        REQUIRE(static_cast<bool>(store->AddParameter("User.Port", PlumeTypes::DataPort)));
    }

    // 같은 이름이라도 타입이 다르면 묶지 않는다.
    REQUIRE(static_cast<bool>(user.AddParameter("User.Mode", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(system.AddParameter("User.Mode", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(system.AddParameter("System.Only", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(user.SetFloat("Rate", 5.0f)));
    REQUIRE(static_cast<bool>(user.SetInt("Mode", 9)));
    // 결합은 곧바로 한 번 복사한다(system이 먼저 받았으므로 emitter도 결합 때 받는다).
    REQUIRE(static_cast<bool>(user.Bind(system)));
    CHECK(system.ValuesDirty());
    REQUIRE(static_cast<bool>(system.Bind(emitter)));
    CHECK(user.Bind(user).Error() == ErrorCode::InvalidArgument);
    CHECK(user.BindingCount() == 1);
    CHECK(system.GetFloat("User.Rate").Value() == 5.0f);
    CHECK(emitter.GetFloat("User.Rate").Value() == 5.0f);
    CHECK(system.GetFloat("User.Mode").Value() == 0.0f);
    user.Tick();
    system.Tick();
    emitter.Tick();
    CHECK(emitter.GetFloat("User.Rate").Value() == 5.0f);
    CHECK(!system.ValuesDirty());

    // 한 프레임: 원본부터 Tick하면 사슬 끝까지 간다.
    REQUIRE(static_cast<bool>(user.SetFloat("Rate", 6.0f)));
    REQUIRE(static_cast<bool>(user.SetObject("Mesh", MakeHandle(11))));
    REQUIRE(static_cast<bool>(user.SetPort("Port", MakeHandle(12))));
    user.Tick();
    CHECK(system.ValuesDirty());
    CHECK(system.ObjectsDirty());
    CHECK(system.PortsDirty());
    CHECK(!user.ValuesDirty());
    system.Tick();
    CHECK(emitter.GetFloat("User.Rate").Value() == 6.0f);
    CHECK(emitter.GetObject("User.Mesh").Value() == MakeHandle(11));
    CHECK(emitter.GetPort("User.Port").Value() == MakeHandle(12));
    CHECK(emitter.ValuesDirty() && emitter.ObjectsDirty() && emitter.PortsDirty());
    emitter.Tick();
    CHECK(!emitter.ValuesDirty());

    // 표지가 없으면 Tick은 복사하지 않는다(대상에서 바꾼 값이 남는다).
    REQUIRE(static_cast<bool>(system.SetFloat("User.Rate", -1.0f)));
    system.Tick();
    user.Tick();
    CHECK(system.GetFloat("User.Rate").Value() == -1.0f);
    CHECK(emitter.GetFloat("User.Rate").Value() == -1.0f);
    // 값만 바뀌면 객체는 옮기지 않는다.
    REQUIRE(static_cast<bool>(emitter.SetObject("User.Mesh", MakeHandle(99))));
    emitter.Tick();
    REQUIRE(static_cast<bool>(user.SetFloat("Rate", 7.0f)));
    user.Tick();
    system.Tick();
    CHECK(emitter.GetObject("User.Mesh").Value() == MakeHandle(99));
    CHECK(emitter.GetFloat("User.Rate").Value() == 7.0f);

    user.Unbind(system);
    CHECK(user.BindingCount() == 0);
    REQUIRE(static_cast<bool>(user.SetFloat("Rate", 8.0f)));
    user.Tick();
    CHECK(system.GetFloat("User.Rate").Value() == 7.0f);
}

TEST(Plume_StoreRebindsAfterLayoutChanges) {
    PlumeParameterStore source;
    PlumeParameterStore target;
    REQUIRE(static_cast<bool>(source.AddParameter("A", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(source.AddParameter("B", PlumeTypes::Vec2)));
    REQUIRE(static_cast<bool>(source.AddParameter("C", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(target.AddParameter("C", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(source.SetFloat("A", 1.0f)));
    REQUIRE(static_cast<bool>(source.SetVec2("B", Vec2(2.0f, 3.0f))));
    REQUIRE(static_cast<bool>(source.SetInt("C", 4)));
    REQUIRE(static_cast<bool>(source.Bind(target)));
    CHECK(target.GetInt("C").Value() == 4);

    // 대상에 더하면 새 쌍이 묶이고 곧바로 복사된다.
    REQUIRE(static_cast<bool>(target.AddParameter("B", PlumeTypes::Vec2)));
    CHECK(target.GetVec2("B").Value() == Vec2(2.0f, 3.0f));
    // 원본에서 지우면 offset이 바뀌어도 남은 쌍이 맞게 옮겨진다.
    REQUIRE(static_cast<bool>(source.RemoveParameter("A")));
    REQUIRE(static_cast<bool>(source.SetInt("C", 5)));
    REQUIRE(static_cast<bool>(source.SetVec2("B", Vec2(6.0f, 7.0f))));
    source.Tick();
    CHECK(target.GetInt("C").Value() == 5);
    CHECK(target.GetVec2("B").Value() == Vec2(6.0f, 7.0f));
    // 대상에서 지운 쌍은 더 옮기지 않는다.
    REQUIRE(static_cast<bool>(target.RemoveParameter("B")));
    REQUIRE(static_cast<bool>(source.SetInt("C", 8)));
    source.Tick();
    CHECK(target.GetInt("C").Value() == 8);
}

TEST(Plume_StoreDestructionUnbindsBothSides) {
    PlumeParameterStore source;
    REQUIRE(static_cast<bool>(source.AddParameter("A", PlumeTypes::Float)));
    {
        PlumeParameterStore target;
        REQUIRE(static_cast<bool>(target.AddParameter("A", PlumeTypes::Float)));
        REQUIRE(static_cast<bool>(source.Bind(target)));
        CHECK(source.BindingCount() == 1);
        CHECK(target.SourceCount() == 1);
    }

    CHECK(source.BindingCount() == 0);
    REQUIRE(static_cast<bool>(source.SetFloat("A", 1.0f)));
    source.Tick();

    PlumeParameterStore target;
    REQUIRE(static_cast<bool>(target.AddParameter("A", PlumeTypes::Float)));
    {
        PlumeParameterStore early;
        REQUIRE(static_cast<bool>(early.AddParameter("A", PlumeTypes::Float)));
        REQUIRE(static_cast<bool>(early.Bind(target)));
        REQUIRE(static_cast<bool>(source.Bind(target)));
        CHECK(target.SourceCount() == 2);
    }

    // 없어진 원본은 대상의 원본 목록에서도 빠진다.
    CHECK(target.SourceCount() == 1);

    // 원본 하나가 없어져도 남은 원본의 결합은 그대로이고, 대상의 layout 변경이 없어진 원본을
    // 건드리지 않는다.
    REQUIRE(static_cast<bool>(target.AddParameter("B", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(source.SetFloat("A", 2.0f)));
    source.Tick();
    CHECK(target.GetFloat("A").Value() == 2.0f);
}

TEST(Plume_StorePositionsFollowTileOrigin) {
    PlumeParameterStore source;
    PlumeParameterStore target;
    REQUIRE(static_cast<bool>(source.AddParameter("Engine.Owner.Position", PlumeTypes::Position)));
    REQUIRE(static_cast<bool>(target.AddParameter("Engine.Owner.Position", PlumeTypes::Position)));
    const Vec3d far(12345678.5, -9876543.25, 100.0);
    REQUIRE(static_cast<bool>(source.SetPosition("Engine.Owner.Position", far)));
    CHECK(source.PositionsDirty());
    CHECK(source.ValuesDirty());
    // 원점에서 먼 값은 float로 그대로 담지 못한다. tile 원점을 빼면 정확하다.
    source.SetLwcTileOrigin(Vec3d(12345600.0, -9876500.0, 0.0));
    CHECK(FloatAt(source, "Engine.Owner.Position", 0) == 78.5f);
    CHECK(FloatAt(source, "Engine.Owner.Position", 1) == -43.25f);
    CHECK(FloatAt(source, "Engine.Owner.Position", 2) == 100.0f);
    // 결합은 원값을 옮기고 대상은 자기 원점으로 float 값을 만든다.
    target.SetLwcTileOrigin(Vec3d(12345000.0, -9876000.0, 50.0));
    REQUIRE(static_cast<bool>(source.Bind(target)));
    CHECK(target.GetPosition("Engine.Owner.Position").Value() == far);
    CHECK(FloatAt(target, "Engine.Owner.Position", 0) == 678.5f);
    CHECK(FloatAt(target, "Engine.Owner.Position", 2) == 50.0f);
    target.Tick();
    REQUIRE(static_cast<bool>(
        source.SetPosition("Engine.Owner.Position", Vec3d(12345001.0, -9876001.0, 51.0))));
    source.Tick();
    CHECK(target.PositionsDirty());
    CHECK(FloatAt(target, "Engine.Owner.Position", 0) == 1.0f);
    CHECK(FloatAt(target, "Engine.Owner.Position", 1) == -1.0f);
    CHECK(FloatAt(target, "Engine.Owner.Position", 2) == 1.0f);
    // 결합된 뒤 대상 원점을 옮기면 대상 float 값만 다시 계산되고 원값은 그대로다.
    target.SetLwcTileOrigin(Vec3d(12345001.0, -9876001.0, 0.0));
    CHECK(FloatAt(target, "Engine.Owner.Position", 0) == 0.0f);
    CHECK(FloatAt(target, "Engine.Owner.Position", 1) == 0.0f);
    CHECK(FloatAt(target, "Engine.Owner.Position", 2) == 51.0f);
    CHECK(target.GetPosition("Engine.Owner.Position").Value() ==
          Vec3d(12345001.0, -9876001.0, 51.0));
    CHECK(FloatAt(source, "Engine.Owner.Position", 0) == -599.0f);
}

TEST(Plume_StoreBoundSlotsSurviveRemoval) {
    PlumeParameterStore source;
    PlumeParameterStore target;
    const char* const names[] = {"MeshA", "MeshB", "PortA", "PortB", "PosA", "PosB"};
    const PlumeTypeId types[] = {PlumeTypes::StaticMesh, PlumeTypes::StaticMesh,
                                 PlumeTypes::DataPort,   PlumeTypes::DataPort,
                                 PlumeTypes::Position,   PlumeTypes::Position};
    for (usize index = 0; index < 6; ++index) {
        REQUIRE(static_cast<bool>(source.AddParameter(names[index], types[index])));
        REQUIRE(static_cast<bool>(target.AddParameter(names[index], types[index])));
    }

    REQUIRE(static_cast<bool>(source.Bind(target)));
    // 원본에서 앞 slot을 지우면 뒤 slot들이 당겨지고 결합 slot 쌍도 다시 만들어진다.
    REQUIRE(static_cast<bool>(source.RemoveParameter("MeshA")));
    REQUIRE(static_cast<bool>(source.RemoveParameter("PortA")));
    REQUIRE(static_cast<bool>(source.RemoveParameter("PosA")));
    REQUIRE(static_cast<bool>(source.SetObject("MeshB", MakeHandle(21))));
    REQUIRE(static_cast<bool>(source.SetPort("PortB", MakeHandle(22))));
    REQUIRE(static_cast<bool>(source.SetPosition("PosB", Vec3d(1.0, 2.0, 3.0))));
    source.Tick();
    CHECK(target.GetObject("MeshB").Value() == MakeHandle(21));
    CHECK(target.GetPort("PortB").Value() == MakeHandle(22));
    CHECK(target.GetPosition("PosB").Value() == Vec3d(1.0, 2.0, 3.0));
    CHECK(target.GetObject("MeshA").Value().IsNull());
    CHECK(target.GetPort("PortA").Value().IsNull());
    // 대상에서 앞 slot을 지워도 남은 쌍이 맞는 slot에 쓴다.
    REQUIRE(static_cast<bool>(target.RemoveParameter("MeshA")));
    REQUIRE(static_cast<bool>(target.RemoveParameter("PortA")));
    REQUIRE(static_cast<bool>(target.RemoveParameter("PosA")));
    REQUIRE(static_cast<bool>(source.SetObject("MeshB", MakeHandle(31))));
    REQUIRE(static_cast<bool>(source.SetPort("PortB", MakeHandle(32))));
    REQUIRE(static_cast<bool>(source.SetPosition("PosB", Vec3d(4.0, 5.0, 6.0))));
    source.Tick();
    CHECK(target.GetObject("MeshB").Value() == MakeHandle(31));
    CHECK(target.GetPort("PortB").Value() == MakeHandle(32));
    CHECK(target.GetPosition("PosB").Value() == Vec3d(4.0, 5.0, 6.0));
    CHECK(FloatAt(target, "PosB", 2) == 6.0f);
}

} // namespace plume_parameter_store_tests_file
