#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <Plume/PlumeChannelData.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelStore.h>
#include <Plume/PlumeChannelValue.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

// PU11b1 채널 layout·원소 묶음·자료 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.12절): 게임 저장 타입 표, 거부 타입, 이름 검사, Find,
// SameShape, 묶음 Grow·Append·Clear·Swap, 요청 붙이기·쓴 차례·소비·프레임 돌리기·generation·OOM.
namespace plume_channel_data_tests_file {

using namespace rocks;
using plume_hand_test::BatchLogs;

namespace {

constexpr uint64 ChannelPackageId = 0x9C00;
constexpr uint64 ChannelAssetId = 0x9C01;

// fail이 참이면 모든 할당이 실패하는 allocator다.
class SwitchAllocator final : public Allocator {
public:
    explicit SwitchAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (fail) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    bool fail = false;

private:
    Allocator& inner_;
};

struct Scene {
    Scene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(ChannelPackageId), PackageKind::Editor);
        if (!made) {
            ready = false;
            return;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        channel = asset_test::Make<Asset>(registry, TypeIdOf<PlumeChannel>(), package, "");
        ready = !channel.IsNull();
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    PlumeChannel& Channel() noexcept {
        return *asset_test::Pointer<PlumeChannel>(*env.source, channel);
    }

    bool Add(StringView name, StringView type) noexcept {
        return AddNames(Of(name), Of(type));
    }

    bool AddNames(Name name, Name type) noexcept {
        PlumeChannelVariable variable;
        variable.name = name;
        variable.type = type;
        return Channel().variables.TryPushBack(variable).IsOk();
    }

    Result<SharedPtr<const PlumeChannelLayout>> Layout() noexcept {
        return PlumeChannelLayout::Make(env.allocator, Channel(),
                                        asset_test::FixedId(ChannelAssetId), env.names);
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    ObjectHandle channel{};
    bool ready = false;
};

// 변수 둘(Hit position, Count int)의 layout이다.
SharedPtr<const PlumeChannelLayout> HitLayout(Scene& scene) noexcept {
    if (!scene.Add("Hit", "position") || !scene.Add("Count", "int")) {
        return {};
    }

    auto layout = scene.Layout();
    return layout ? layout.Value() : SharedPtr<const PlumeChannelLayout>();
}

double ReadDouble(const uint8* bytes, usize component) noexcept {
    double value = 0.0;
    platform::MemoryCopy(&value, bytes + component * sizeof(double), sizeof(double));
    return value;
}

void WriteDouble(uint8* bytes, usize component, double value) noexcept {
    platform::MemoryCopy(bytes + component * sizeof(double), &value, sizeof(double));
}

int32 ReadInt(const uint8* bytes) noexcept {
    int32 value = 0;
    platform::MemoryCopy(&value, bytes, sizeof(int32));
    return value;
}

void WriteInt(uint8* bytes, int32 value) noexcept {
    platform::MemoryCopy(bytes, &value, sizeof(int32));
}

// data에 가시성 visibility로 원소 하나(Hit.x = x, Count = count)를 쓴다.
bool WriteOne(PlumeChannelData& data, PlumeChannelVisibility visibility, double x,
              int32 count) noexcept {
    auto span = data.TryBeginWrite(1, visibility);
    if (!span) {
        return false;
    }

    WriteDouble(data.PendingElement(span.Value(), PlumeChannelSlot{0}, 0), 0, x);
    WriteInt(data.PendingElement(span.Value(), PlumeChannelSlot{1}, 0), count);
    return true;
}

} // namespace

// 12.14.5절 표: 타입마다 게임 저장 성분과 byte 수.
TEST(Plume_ChannelLayoutStorageTypes) {
    struct Case {
        const char* type;
        PlumeChannelComponent component;
        uint32 count;
    };

    const Case cases[] = {
        {"float", PlumeChannelComponent::Double, 1},
        {"double", PlumeChannelComponent::Double, 1},
        {"vec2", PlumeChannelComponent::Double, 2},
        {"vec3", PlumeChannelComponent::Double, 3},
        {"vec4", PlumeChannelComponent::Double, 4},
        {"quat", PlumeChannelComponent::Double, 4},
        {"position", PlumeChannelComponent::Double, 3},
        {"color", PlumeChannelComponent::Float, 4},
        {"int", PlumeChannelComponent::Int32, 1},
        {"bool", PlumeChannelComponent::Int32, 1},
        {"id", PlumeChannelComponent::Int32, 2},
        {"randInfo", PlumeChannelComponent::Int32, 3},
    };

    for (const Case& item : cases) {
        Scene scene;
        REQUIRE(scene.ready);
        REQUIRE(scene.Add("Value", item.type));
        auto layout = scene.Layout();
        REQUIRE(layout);
        const PlumeChannelLayoutVariable& variable = layout.Value()->Variables()[0];
        CHECK(variable.components.Size() == item.count);
        for (PlumeChannelComponent component : variable.components) {
            CHECK(component == item.component);
        }

        CHECK(variable.elementBytes == item.count * PlumeChannelComponentBytes(item.component));
        CHECK(layout.Value()->Asset() == asset_test::FixedId(ChannelAssetId));
    }
}

// 등록 struct는 성분을 표 규칙으로 펼친다(position·float 성분은 double, int는 int32). 사용자
// enum은 int32 하나다.
TEST(Plume_ChannelLayoutStructAndEnum) {
    Scene scene;
    REQUIRE(scene.ready);
    const PlumeStructMember inner[] = {{"Where", PlumeTypes::Position}, {"Hits", PlumeTypes::Int}};
    auto innerType = PlumeTypeRegistry::RegisterStruct("ChannelTestInner", inner);
    REQUIRE(innerType);
    const PlumeStructMember outer[] = {{"Strength", PlumeTypes::Float},
                                       {"Inner", innerType.Value()}};
    REQUIRE(PlumeTypeRegistry::RegisterStruct("ChannelTestOuter", outer));
    const PlumeEnumValue values[] = {{"Small", 0}, {"Large", 1}};
    REQUIRE(PlumeTypeRegistry::RegisterEnum("ChannelTestSize", values));
    REQUIRE(scene.Add("Burst", "ChannelTestOuter"));
    REQUIRE(scene.Add("Size", "ChannelTestSize"));
    auto layout = scene.Layout();
    REQUIRE(layout);
    const PlumeChannelLayoutVariable& burst = layout.Value()->Variables()[0];
    const PlumeChannelComponent expected[] = {
        PlumeChannelComponent::Double, PlumeChannelComponent::Double, PlumeChannelComponent::Double,
        PlumeChannelComponent::Double, PlumeChannelComponent::Int32};
    REQUIRE(burst.components.Size() == 5);
    for (usize index = 0; index < 5; ++index) {
        CHECK(burst.components[index] == expected[index]);
    }

    CHECK(burst.elementBytes == 4 * 8 + 4);
    const PlumeChannelLayoutVariable& size = layout.Value()->Variables()[1];
    REQUIRE(size.components.Size() == 1);
    CHECK(size.components[0] == PlumeChannelComponent::Int32);
}

// 채널에 둘 수 없는 타입(UE IsAllowedType)·이름 검사는 CorruptData와 Error 한 줄이다.
TEST(Plume_ChannelLayoutRejects) {
    const PlumeStructMember halfMember[] = {{"Soft", PlumeTypes::Half}};
    REQUIRE(PlumeTypeRegistry::RegisterStruct("ChannelTestHalfStruct", halfMember));
    const char* rejected[] = {
        "half",      "halfVec2",     "halfVec3",       "halfVec4", "matrix",
        "object",    "material",     "staticMesh",     "texture",  "renderTarget",
        "dataPort",  "parameterMap", "genericNumeric", "wildcard", "ChannelTestHalfStruct",
        "NoSuchType"};
    for (const char* type : rejected) {
        Scene scene;
        REQUIRE(scene.ready);
        REQUIRE(scene.Add("Value", type));
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        auto layout = scene.Layout();
        REQUIRE(!layout);
        CHECK(layout.Error() == ErrorCode::CorruptData);
        CHECK(logs.WarningCount() == 1);
    }

    enum class Break {
        EmptyName,
        Twice,
        TwiceCase,
        NoType
    };
    for (Break kind : {Break::EmptyName, Break::Twice, Break::TwiceCase, Break::NoType}) {
        Scene scene;
        REQUIRE(scene.ready);
        switch (kind) {
        case Break::EmptyName:
            REQUIRE(scene.AddNames(Name{}, scene.Of("int")));
            break;
        case Break::Twice:
            REQUIRE(scene.Add("Hit", "int") && scene.Add("Hit", "float"));
            break;
        case Break::TwiceCase:
            REQUIRE(scene.Add("Hit", "int") && scene.Add("HIT", "int"));
            break;
        case Break::NoType:
            REQUIRE(scene.AddNames(scene.Of("Hit"), Name{}));
            break;
        }

        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        auto layout = scene.Layout();
        REQUIRE(!layout);
        CHECK(layout.Error() == ErrorCode::CorruptData);
        CHECK(logs.WarningCount() == 1);
    }
}

// 변수 없는 채널은 빈 layout이다(UE도 변수 없는 채널을 만든다).
TEST(Plume_ChannelLayoutEmpty) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = scene.Layout();
    REQUIRE(layout);
    CHECK(layout.Value()->Variables().Size() == 0);
    PlumeChannelData data(scene.env.allocator, layout.Value());
    REQUIRE(data.TryBeginWrite(3, PlumeChannelVisibility::Game));
    const PlumeChannelConsumed consumed = data.Consume();
    CHECK(consumed.gameCount == 3);
    CHECK(data.Game(false).Count() == 3);
}

// Find: 대소문자 무시, NotFound·TypeMismatch, float↔double은 맞음. IndexOf·SameShape.
TEST(Plume_ChannelLayoutFindAndShape) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add("Speed", "float") && scene.Add("Hit", "position") &&
            scene.Add("Mass", "double"));
    auto layout = scene.Layout();
    REQUIRE(layout);
    const PlumeChannelLayout& value = *layout.Value();
    auto speed = value.Find("SPEED", PlumeTypes::Float);
    REQUIRE(speed);
    CHECK(speed.Value().variable == 0);
    CHECK(value.Find("speed", PlumeTypes::Double).IsOk());
    CHECK(value.Find("Mass", PlumeTypes::Float).IsOk());
    CHECK(value.Find("Hit", PlumeTypes::Vec3).Error() == ErrorCode::TypeMismatch);
    CHECK(value.Find("Speed", PlumeTypes::Int).Error() == ErrorCode::TypeMismatch);
    CHECK(value.Find("Missing", PlumeTypes::Float).Error() == ErrorCode::NotFound);
    CHECK(value.IndexOf("hit") == 1);
    CHECK(value.IndexOf("Missing") == -1);

    auto again = scene.Layout();
    REQUIRE(again);
    CHECK(value.SameShape(*again.Value()));
    REQUIRE(scene.Add("Extra", "int"));
    auto bigger = scene.Layout();
    REQUIRE(bigger);
    CHECK(!value.SameShape(*bigger.Value()));
    scene.Channel().variables[3].type = scene.Of("float");
    auto retyped = scene.Layout();
    REQUIRE(retyped);
    CHECK(!bigger.Value()->SameShape(*retyped.Value()));
    scene.Channel().variables[3].type = scene.Of("int");
    scene.Channel().variables[3].name = scene.Of("Other");
    auto renamed = scene.Layout();
    REQUIRE(renamed);
    CHECK(!bigger.Value()->SameShape(*renamed.Value()));
}

// 묶음: Grow는 0으로 채우고 첫 번호를 준다, Append는 범위를 복사, Clear는 수만 0, SwapWith.
TEST(Plume_ChannelStoreGrowAppendSwap) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    PlumeChannelStore store(scene.env.allocator, layout);
    CHECK(store.Count() == 0);
    auto first = store.TryGrow(3);
    REQUIRE(first);
    CHECK(first.Value() == 0);
    CHECK(store.Count() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(ReadDouble(store.Element(PlumeChannelSlot{0}, index), 2) == 0.0);
        CHECK(ReadInt(store.Element(PlumeChannelSlot{1}, index)) == 0);
        WriteDouble(store.Element(PlumeChannelSlot{0}, index), 0, 1.0e9 + index);
        WriteInt(store.Element(PlumeChannelSlot{1}, index), static_cast<int32>(10 + index));
    }

    PlumeChannelStore other(scene.env.allocator, layout);
    REQUIRE(other.TryGrow(1));
    REQUIRE(other.TryAppend(store, 1, 2));
    CHECK(other.Count() == 3);
    CHECK(ReadDouble(other.Element(PlumeChannelSlot{0}, 1), 0) == 1.0e9 + 1);
    CHECK(ReadInt(other.Element(PlumeChannelSlot{1}, 2)) == 12);
    REQUIRE(other.TryAppend(store, 0, 0));
    CHECK(other.Count() == 3);

    store.SwapWith(other);
    CHECK(store.Count() == 3);
    CHECK(ReadInt(store.Element(PlumeChannelSlot{1}, 0)) == 0);
    CHECK(ReadInt(other.Element(PlumeChannelSlot{1}, 0)) == 10);

    store.Clear();
    CHECK(store.Count() == 0);
    auto again = store.TryGrow(2);
    REQUIRE(again);
    CHECK(again.Value() == 0);
    CHECK(ReadInt(store.Element(PlumeChannelSlot{1}, 1)) == 0);
}

// 묶음 할당 실패는 바꾸지 않는다.
TEST(Plume_ChannelStoreOutOfMemory) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    SwitchAllocator allocator(scene.env.allocator);
    PlumeChannelStore store(allocator, layout);
    REQUIRE(store.TryGrow(1));
    allocator.fail = true;
    auto grown = store.TryGrow(1000);
    REQUIRE(!grown);
    CHECK(grown.Error() == ErrorCode::OutOfMemory);
    CHECK(store.Count() == 1);
    CHECK(store.TryGrow(NumericLimits<usize>::Max()).Error() == ErrorCode::Overflow);
    CHECK(store.Count() == 1);
}

// 요청: 같은 가시성이 잇달면 한 요청, 다르면 새 요청. 소비는 쓴 차례로 저장소마다 붙인다(PUD573).
TEST(Plume_ChannelDataWriteOrderAndVisibility) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    PlumeChannelData data(scene.env.allocator, layout);
    CHECK(!data.HasPending());
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 1.0, 1));
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 2.0, 2));
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Cpu, 3.0, 3));
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 4.0, 4));
    REQUIRE(WriteOne(data, PlumeChannelVisibility::All, 5.0, 5));
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Gpu, 6.0, 6));
    CHECK(data.HasPending());
    const PlumeChannelConsumed consumed = data.Consume();
    CHECK(!consumed.outOfMemory);
    CHECK(consumed.requests == 5);
    CHECK(consumed.gameFirst == 0);
    CHECK(consumed.gameCount == 4);
    CHECK(!data.HasPending());

    const PlumeChannelStore& game = data.Game(false);
    const int32 gameExpected[] = {1, 2, 4, 5};
    REQUIRE(game.Count() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(ReadInt(game.Element(PlumeChannelSlot{1}, index)) == gameExpected[index]);
    }

    const PlumeChannelStore& cpu = data.Cpu(false);
    REQUIRE(cpu.Count() == 2);
    CHECK(ReadInt(cpu.Element(PlumeChannelSlot{1}, 0)) == 3);
    CHECK(ReadDouble(cpu.Element(PlumeChannelSlot{0}, 1), 0) == 5.0);
    const PlumeChannelStore& gpu = data.Gpu();
    REQUIRE(gpu.Count() == 2);
    CHECK(ReadInt(gpu.Element(PlumeChannelSlot{1}, 0)) == 5);
    CHECK(ReadInt(gpu.Element(PlumeChannelSlot{1}, 1)) == 6);

    // 두 번째 소비는 붙인 뒤로 이어 붙인다.
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 7.0, 7));
    const PlumeChannelConsumed next = data.Consume();
    CHECK(next.gameFirst == 4);
    CHECK(next.gameCount == 1);
    CHECK(next.requests == 1);
    // 요청 없는 소비는 빈 범위다.
    const PlumeChannelConsumed empty = data.Consume();
    CHECK(empty.requests == 0 && empty.gameCount == 0 && empty.gameFirst == 5);
}

// 쓴 자리 표지: 표지가 다르면 가시성이 같아도 새 요청이고, 소비 결과가 표지마다 원소를 센다.
// 잘못된 인자는 InvalidArgument이고 바꾸지 않는다.
TEST(Plume_ChannelDataSourceTags) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    PlumeChannelData data(scene.env.allocator, layout);
    auto a = data.TryBeginWrite(2, PlumeChannelVisibility::Game, 0);
    auto b = data.TryBeginWrite(3, PlumeChannelVisibility::Game, 0);
    auto c = data.TryBeginWrite(4, PlumeChannelVisibility::Game, 3);
    auto d = data.TryBeginWrite(1, PlumeChannelVisibility::Game, PlumeChannelSourceCount - 1);
    REQUIRE(a && b && c && d);
    CHECK(a.Value().request == b.Value().request);
    CHECK(c.Value().request == a.Value().request + 1);
    CHECK(d.Value().request == c.Value().request + 1);
    CHECK(c.Value().first == 0);

    CHECK(data.TryBeginWrite(0, PlumeChannelVisibility::Game).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(data.TryBeginWrite(1, PlumeChannelVisibility::None).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(data.TryBeginWrite(1, static_cast<PlumeChannelVisibility>(8)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(data.TryBeginWrite(1, PlumeChannelVisibility::Game, PlumeChannelSourceCount).Error() ==
          ErrorCode::InvalidArgument);

    const PlumeChannelConsumed consumed = data.Consume();
    CHECK(consumed.requests == 3);
    CHECK(consumed.gameCount == 10);
    CHECK(consumed.sourceElements[0] == 5);
    CHECK(consumed.sourceElements[3] == 4);
    CHECK(consumed.sourceElements[PlumeChannelSourceCount - 1] == 1);
    CHECK(consumed.sourceElements[1] == 0);
    CHECK(consumed.pendingElements == 0);
}

// 값 종류 판정: float·double은 Float, 사용자 enum은 Int, vec3와 position은 따로다.
TEST(Plume_ChannelValueAccepts) {
    CHECK(PlumeChannelAccepts(PlumeTypes::Float, PlumeChannelValueKind::Float));
    CHECK(PlumeChannelAccepts(PlumeTypes::Double, PlumeChannelValueKind::Float));
    CHECK(PlumeChannelAccepts(PlumeTypes::Vec3, PlumeChannelValueKind::Vec3));
    CHECK(!PlumeChannelAccepts(PlumeTypes::Vec3, PlumeChannelValueKind::Position));
    CHECK(!PlumeChannelAccepts(PlumeTypes::Position, PlumeChannelValueKind::Vec3));
    CHECK(PlumeChannelAccepts(PlumeTypes::Position, PlumeChannelValueKind::Position));
    CHECK(PlumeChannelAccepts(PlumeTypes::Color, PlumeChannelValueKind::Color));
    CHECK(!PlumeChannelAccepts(PlumeTypes::Color, PlumeChannelValueKind::Vec4));
    CHECK(PlumeChannelAccepts(PlumeTypes::Int, PlumeChannelValueKind::Int));
    CHECK(!PlumeChannelAccepts(PlumeTypes::Bool, PlumeChannelValueKind::Int));
    CHECK(PlumeChannelAccepts(PlumeTypes::Bool, PlumeChannelValueKind::Bool));
    CHECK(PlumeChannelAccepts(PlumeTypes::Id, PlumeChannelValueKind::Id));
    CHECK(PlumeChannelAccepts(PlumeTypes::Quat, PlumeChannelValueKind::Quat));
    CHECK(PlumeChannelAccepts(PlumeTypes::Vec2, PlumeChannelValueKind::Vec2));
    CHECK(PlumeChannelAccepts(PlumeTypes::Vec4, PlumeChannelValueKind::Vec4));
    CHECK(!PlumeChannelAccepts(PlumeTypes::RandInfo, PlumeChannelValueKind::Int));
    const PlumeEnumValue values[] = {{"A", 0}, {"B", 1}};
    auto size = PlumeTypeRegistry::RegisterEnum("ChannelTestAccepts", values);
    REQUIRE(size);
    CHECK(PlumeChannelAccepts(size.Value(), PlumeChannelValueKind::Int));
    CHECK(!PlumeChannelAccepts(size.Value(), PlumeChannelValueKind::Float));
    CHECK(StringView(PlumeChannelValueKindName(PlumeChannelValueKind::Position)) == "position");
}

// 여러 원소 쓰기: 잇단 쓰기의 자리는 같은 요청 안에서 이어지고, 먼저 얻은 자리도 계속 쓸 수 있다.
TEST(Plume_ChannelDataJoinedWrites) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    PlumeChannelData data(scene.env.allocator, layout);
    auto a = data.TryBeginWrite(2, PlumeChannelVisibility::Game);
    auto b = data.TryBeginWrite(3, PlumeChannelVisibility::Game);
    REQUIRE(a && b);
    CHECK(a.Value().request == b.Value().request);
    CHECK(a.Value().first == 0 && b.Value().first == 2);
    CHECK(data.IsCurrent(a.Value()) && data.IsCurrent(b.Value()));
    // a는 b가 묶음을 늘린 뒤에 쓴다(주소를 쥐지 않으므로 늘어도 맞다).
    WriteInt(data.PendingElement(a.Value(), PlumeChannelSlot{1}, 1), 21);
    WriteInt(data.PendingElement(b.Value(), PlumeChannelSlot{1}, 2), 34);
    data.Consume();
    CHECK(ReadInt(data.Game(false).Element(PlumeChannelSlot{1}, 1)) == 21);
    CHECK(ReadInt(data.Game(false).Element(PlumeChannelSlot{1}, 4)) == 34);
    CHECK(ReadInt(data.Game(false).Element(PlumeChannelSlot{1}, 0)) == 0);
}

// generation: 소비와 프레임 시작 뒤의 자리는 낡았다(PUD581).
TEST(Plume_ChannelDataGeneration) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    PlumeChannelData data(scene.env.allocator, layout);
    const uint64 start = data.Generation();
    auto span = data.TryBeginWrite(1, PlumeChannelVisibility::Game);
    REQUIRE(span);
    CHECK(data.IsCurrent(span.Value()));
    data.Consume();
    CHECK(!data.IsCurrent(span.Value()));
    CHECK(data.Generation() == start + 1);
    auto second = data.TryBeginWrite(1, PlumeChannelVisibility::Game);
    REQUIRE(second);
    data.BeginFrame(true);
    CHECK(!data.IsCurrent(second.Value()));
    CHECK(data.Generation() == start + 2);
}

// 프레임: keep이면 지금이 이전이 되고, 아니면 이전도 빈다. gpu는 비운다. 소비하지 않은 요청은
// 남아 다음 소비에 들어간다.
TEST(Plume_ChannelDataBeginFrame) {
    for (bool keep : {true, false}) {
        Scene scene;
        REQUIRE(scene.ready);
        auto layout = HitLayout(scene);
        REQUIRE(layout);
        PlumeChannelData data(scene.env.allocator, layout);
        REQUIRE(WriteOne(data, PlumeChannelVisibility::All, 1.0, 1));
        data.Consume();
        REQUIRE(WriteOne(data, PlumeChannelVisibility::All, 2.0, 2));
        data.BeginFrame(keep);
        CHECK(data.Game(false).Count() == 0);
        CHECK(data.Cpu(false).Count() == 0);
        CHECK(data.Gpu().Count() == 0);
        CHECK(data.Game(true).Count() == (keep ? 1u : 0u));
        CHECK(data.Cpu(true).Count() == (keep ? 1u : 0u));
        if (keep) {
            CHECK(ReadInt(data.Game(true).Element(PlumeChannelSlot{1}, 0)) == 1);
        }

        CHECK(data.HasPending());
        const PlumeChannelConsumed consumed = data.Consume();
        CHECK(consumed.gameFirst == 0 && consumed.gameCount == 1);
        CHECK(ReadInt(data.Game(false).Element(PlumeChannelSlot{1}, 0)) == 2);
        // 한 프레임 더: 이전은 바로 앞 프레임 것만이다.
        data.BeginFrame(keep);
        CHECK(data.Game(true).Count() == (keep ? 1u : 0u));
        if (keep) {
            CHECK(ReadInt(data.Game(true).Element(PlumeChannelSlot{1}, 0)) == 2);
        }
    }
}

// OOM: 쓰기 실패는 요청을 남기지 않는다. 소비 중 실패는 그 요청부터 남기고(반쯤 붙이지 않음) 다음
// 소비에 붙인다.
TEST(Plume_ChannelDataOutOfMemory) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    SwitchAllocator allocator(scene.env.allocator);
    PlumeChannelData data(allocator, layout);
    allocator.fail = true;
    auto failed = data.TryBeginWrite(1, PlumeChannelVisibility::Game);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    CHECK(!data.HasPending());

    allocator.fail = false;
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 1.0, 1));
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Cpu, 2.0, 2));
    // game은 자리가 없어 첫 요청부터 실패한다.
    allocator.fail = true;
    const uint64 before = data.Generation();
    const PlumeChannelConsumed stuck = data.Consume();
    // 실패한 소비도 generation을 올린다(남은 요청 번호가 당겨진다 — 그 자리는 낡는다).
    CHECK(data.Generation() == before + 1);
    CHECK(stuck.outOfMemory);
    CHECK(stuck.requests == 0 && stuck.gameCount == 0);
    CHECK(stuck.pendingElements == 2);
    CHECK(data.PendingElementCount() == 2);
    CHECK(stuck.sourceElements[0] == 0);
    CHECK(data.Game(false).Count() == 0 && data.Cpu(false).Count() == 0);
    CHECK(data.HasPending());

    allocator.fail = false;
    const PlumeChannelConsumed consumed = data.Consume();
    CHECK(!consumed.outOfMemory);
    CHECK(consumed.requests == 2 && consumed.gameCount == 1);
    CHECK(data.Cpu(false).Count() == 1);
    CHECK(ReadInt(data.Cpu(false).Element(PlumeChannelSlot{1}, 0)) == 2);

    // 둘째 요청에서 실패: 첫 요청은 붙고 둘째부터 남는다. 프레임을 열어 game·cpu를 비운다(잡아 둔
    // 자리는 남는다 — game 원소 하나는 할당 없이 붙는다).
    data.BeginFrame(false);
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 3.0, 3));
    REQUIRE(data.TryBeginWrite(5000, PlumeChannelVisibility::Cpu));
    allocator.fail = true;
    const PlumeChannelConsumed partial = data.Consume();
    CHECK(partial.outOfMemory);
    CHECK(partial.requests == 1 && partial.gameCount == 1);
    CHECK(partial.pendingElements == 5000);
    CHECK(data.Cpu(false).Count() == 0);
    CHECK(data.HasPending());
    allocator.fail = false;
    const PlumeChannelConsumed rest = data.Consume();
    CHECK(rest.requests == 1 && rest.gameCount == 0);
    CHECK(data.Cpu(false).Count() == 5000);
}

// 포트 붙이기(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.4절):
// 묶음 앞 count 원소를 한 요청으로 붙이고(쓴 차례·표지), count 0은 아무것도 하지 않고, layout이
// 다르거나 count가 원소 수보다 크거나 가시성이 잘못이면 InvalidArgument이고 바꾸지 않는다.
TEST(Plume_ChannelDataAppendStore) {
    Scene scene;
    REQUIRE(scene.ready);
    auto layout = HitLayout(scene);
    REQUIRE(layout);
    PlumeChannelData data(scene.env.allocator, layout);
    PlumeChannelStore store(scene.env.allocator, layout);
    REQUIRE(store.TryGrow(3));
    for (usize index = 0; index < 3; ++index) {
        WriteDouble(store.Element(PlumeChannelSlot{0}, index), 0,
                    10.0 + static_cast<double>(index));
        WriteDouble(store.Element(PlumeChannelSlot{0}, index), 2, -1.5);
        WriteInt(store.Element(PlumeChannelSlot{1}, index), 20 + static_cast<int32>(index));
    }

    // 0개는 요청을 만들지 않는다.
    REQUIRE(data.TryAppendStore(store, 0, PlumeChannelVisibility::Game, 1));
    CHECK(!data.HasPending());

    // 게임 쓰기 하나 뒤에 묶음 앞 둘을 같은 표지로 붙인다(쓴 차례가 남는다).
    REQUIRE(WriteOne(data, PlumeChannelVisibility::Game, 1.0, 1));
    REQUIRE(data.TryAppendStore(store, 2,
                                PlumeChannelVisibility::Game | PlumeChannelVisibility::Cpu, 1));
    CHECK(data.PendingElementCount() == 3);

    // 잘못된 인자는 바꾸지 않는다.
    // 같은 모양이라도 다른 layout 객체는 받지 않는다(새 판의 자료는 새 layout으로 생긴다).
    auto other = scene.Layout();
    REQUIRE(other);
    PlumeChannelStore foreign(scene.env.allocator, other.Value());
    REQUIRE(foreign.TryGrow(1));
    auto wrongLayout = data.TryAppendStore(foreign, 1, PlumeChannelVisibility::Game, 1);
    CHECK(!wrongLayout && wrongLayout.Error() == ErrorCode::InvalidArgument);
    auto tooMany = data.TryAppendStore(store, 4, PlumeChannelVisibility::Game, 1);
    CHECK(!tooMany && tooMany.Error() == ErrorCode::InvalidArgument);
    auto invisible = data.TryAppendStore(store, 1, PlumeChannelVisibility::None, 1);
    CHECK(!invisible && invisible.Error() == ErrorCode::InvalidArgument);
    CHECK(data.PendingElementCount() == 3);

    const PlumeChannelConsumed consumed = data.Consume();
    CHECK(!consumed.outOfMemory);
    CHECK(consumed.requests == 2);
    CHECK(consumed.gameCount == 3);
    CHECK(consumed.sourceElements[0] == 1);
    CHECK(consumed.sourceElements[1] == 2);
    const PlumeChannelStore& game = data.Game(false);
    REQUIRE(game.Count() == 3);
    CHECK(ReadInt(game.Element(PlumeChannelSlot{1}, 0)) == 1);
    CHECK(ReadInt(game.Element(PlumeChannelSlot{1}, 1)) == 20);
    CHECK(ReadInt(game.Element(PlumeChannelSlot{1}, 2)) == 21);
    CHECK(ReadDouble(game.Element(PlumeChannelSlot{0}, 2), 0) == 11.0);
    CHECK(ReadDouble(game.Element(PlumeChannelSlot{0}, 2), 2) == -1.5);
    const PlumeChannelStore& cpu = data.Cpu(false);
    REQUIRE(cpu.Count() == 2);
    CHECK(ReadInt(cpu.Element(PlumeChannelSlot{1}, 1)) == 21);
}

} // namespace plume_channel_data_tests_file
