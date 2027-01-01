// 게임이 읽는 칸 데이터의 시험(Docs/Design/Foliage 8.8절): 형식의 왕복과 손상된 입력, 칸
// 컴포넌트가 쿠킹한 byte에서 식생과 크기를 주는지.
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCookedCellData.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/CookedLevelData.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/ComponentAssetBoundsSource.h>

namespace rocks::test::foliage_cooked_cell_data_tests_file {

namespace {

// 형식의 자리다: 마커 4, 판 2, 묶음 수 4, 묶음마다 인스턴스 수 4.
constexpr usize VersionOffset = 4;
constexpr usize BlockCountOffset = 6;
constexpr usize FirstCountOffset = 10;
constexpr uint64 TypeGuidHigh = 0x464f4c43ull;

FoliagePlacedInstance Plant(float x, uint16 variation) noexcept {
    FoliagePlacedInstance plant;
    plant.position = Vector3<float>(x, -x, 2.0f);
    // z축으로 90도다.
    plant.rotation = Quaternion<float>(0.0f, 0.0f, 0.70710678f, 0.70710678f);
    plant.scale = Vector3<float>(1.0f, 1.5f, 2.0f);
    plant.variation = variation;
    return plant;
}

// 식생이 셋, 없음, 하나인 묶음 셋이다.
Array<uint8> CookedBytes() noexcept {
    Array<FoliageCookedBlock> blocks(FoliageAllocator());
    CHECK(blocks.TryResize(3));
    for (const float x : {100.0f, 200.0f, 300.0f}) {
        CHECK(blocks[0].instances.TryPushBack(
            FoliageCookedInstance::Of(Plant(x, static_cast<uint16>(x)))));
    }

    CHECK(blocks[2].instances.TryPushBack(FoliageCookedInstance::Of(Plant(-50.0f, 0xffff))));
    Array<uint8> bytes(FoliageAllocator());
    CHECK(FoliageCookedCellData::TryWrite(blocks.View(), bytes));
    return bytes;
}

ErrorCode ReadError(Span<const uint8> bytes, usize blocks = 3) noexcept {
    auto read = FoliageCookedCellData::TryRead(bytes, blocks);
    return read ? ErrorCode::None : read.Error();
}

void Patch32(Array<uint8>& bytes, usize offset, uint32 value) noexcept {
    REQUIRE(offset + 4 <= bytes.Size());
    for (usize index = 0; index < 4; ++index) {
        bytes[offset + index] = static_cast<uint8>(value >> (8 * index));
    }
}

// 묶음 셋의 타입을 가진, 편집 데이터가 없는 칸이다. 쿠킹한 레벨에서 온 것과 같다.
struct CookedCell {
    CookedCell() noexcept {
#if ROCKS_WITH_EDITOR_DATA
        for (const uint64 id : {1ull, 2ull, 3ull}) {
            SoftObjectRef<FoliageType> type(allocator);
            REQUIRE(type.TryAssign(TypeId(id), StringView()) && cell.FindOrAddType(type));
        }
#endif
    }

    static AssetId TypeId(uint64 id) noexcept {
        return AssetId{Guid{TypeGuidHigh, id}};
    }

    Result<void> Read(Span<const uint8> bytes) noexcept {
        CookedLevelDataReader reader(bytes);
        return cell.ReadCookedLevelData(reader);
    }

    usize Count(uint32 block) noexcept {
        Array<FoliagePlacedInstance> plants(FoliageAllocator());
        CHECK(cell.CollectInstances(block, IntVec2(7, 7), plants));
        return plants.Size();
    }

    SystemAllocator allocator;
    FoliageCellComponent cell{allocator};
};

// 타입 1만 아는 크기 소스다.
class OneTypeSource final : public ComponentAssetBoundsSource {
public:
    bool Find(const AssetId& asset, ComponentBounds& local) noexcept override {
        ++asked;
        if (asset != CookedCell::TypeId(1)) {
            return false;
        }

        local.origin = Vec3d(0.0, 0.0, 50.0);
        local.boxExtent = Vec3d(10.0, 20.0, 50.0);
        local.sphereRadius = local.boxExtent.Length();
        return true;
    }

    uint32 asked = 0;
};

} // namespace

TEST(Foliage_CookedCellDataRoundTrip) {
    const Array<uint8> bytes = CookedBytes();
    CHECK(bytes.Size() == FirstCountOffset + 3 * 4 + 4 * FoliageCookedCellData::InstanceBytes);
    auto read = FoliageCookedCellData::TryRead(bytes.View(), 3);
    REQUIRE(read && read.Value().Size() == 3);
    CHECK(read.Value()[0].instances.Size() == 3 && read.Value()[1].instances.IsEmpty() &&
          read.Value()[2].instances.Size() == 1);
    const FoliagePlacedInstance expected = Plant(200.0f, 200);
    const FoliagePlacedInstance plant = read.Value()[0].instances[1].ToPlaced();
    CHECK(plant.position == expected.position && plant.scale == expected.scale);
    CHECK(plant.variation == expected.variation);
    CHECK(math::Abs(plant.rotation.z - expected.rotation.z) < 1.0e-4f &&
          math::Abs(plant.rotation.w - expected.rotation.w) < 1.0e-4f);
    CHECK(read.Value()[2].instances[0].variation == 0xffff);

    // 같은 값은 같은 byte다. out에 있던 것은 그대로다.
    Array<uint8> again(FoliageAllocator());
    REQUIRE(again.TryPushBack(uint8{9}));
    REQUIRE(FoliageCookedCellData::TryWrite(read.Value().View(), again));
    REQUIRE(again.Size() == bytes.Size() + 1 && again[0] == 9);
    bool isSame = true;
    for (usize index = 0; index < bytes.Size(); ++index) {
        isSame = isSame && again[index + 1] == bytes[index];
    }

    CHECK(isSame);
}

TEST(Foliage_CookedCellDataRejectsDamage) {
    const Array<uint8> good = CookedBytes();
    CHECK(ReadError(good.View()) == ErrorCode::None);
    CHECK(ReadError(good.View(), 2) == ErrorCode::CorruptData);
    CHECK(ReadError(good.View(), 4) == ErrorCode::CorruptData);
    bool rejectsCuts = true;
    for (usize size = 0; size < good.Size(); ++size) {
        rejectsCuts =
            rejectsCuts && ReadError(good.View().Slice(0, size)) == ErrorCode::CorruptData;
    }

    CHECK(rejectsCuts);
    const usize places = FirstCountOffset + 3 * 4;
    const usize turns = places + 3 * 12;
    const auto damaged = [&good](usize offset, uint32 value) noexcept {
        Array<uint8> bytes(FoliageAllocator());
        CHECK(bytes.TryAppend(good.View()));
        Patch32(bytes, offset, value);
        return ReadError(bytes.View());
    };
    CHECK(damaged(0, 0) == ErrorCode::CorruptData);
    CHECK(damaged(VersionOffset, FoliageCookedCellData::Version + 1) == ErrorCode::CorruptData);
    CHECK(damaged(BlockCountOffset, 0xffffffffu) == ErrorCode::CorruptData);
    CHECK(damaged(FirstCountOffset, 0xffffffffu) == ErrorCode::CorruptData);
    CHECK(damaged(FirstCountOffset, 2) == ErrorCode::CorruptData);
    // 무한대인 자리다.
    CHECK(damaged(places, 0x7f800000u) == ErrorCode::CorruptData);

    Array<uint8> bytes(FoliageAllocator());
    REQUIRE(bytes.TryAppend(good.View()));
    // 길이가 0인 회전이다.
    Patch32(bytes, turns, 0);
    Patch32(bytes, turns + 4, 0);
    CHECK(ReadError(bytes.View()) == ErrorCode::CorruptData);
    REQUIRE(bytes.TryResize(0) && bytes.TryAppend(good.View()) && bytes.TryPushBack(uint8{0}));
    CHECK(ReadError(bytes.View()) == ErrorCode::CorruptData);
}

#if ROCKS_WITH_EDITOR_DATA

TEST(Foliage_CellReadsCookedData) {
    const Array<uint8> bytes = CookedBytes();
    CookedCell cooked;
    CHECK(cooked.Count(0) == 0);
    REQUIRE(cooked.Read(bytes.View()));
    CHECK(cooked.Count(0) == 3 && cooked.Count(1) == 0 && cooked.Count(2) == 1);
    CHECK(cooked.Count(3) == 0);
    Array<FoliagePlacedInstance> plants(FoliageAllocator());
    REQUIRE(cooked.cell.CollectInstances(0, IntVec2(7, 7), plants));
    // 칸 번호로 다시 계산하지 않고 쿠킹한 수를 준다.
    CHECK(plants[0].variation == 100 &&
          plants[2].position == Vector3<float>(300.0f, -300.0f, 2.0f));

    // 손상된 행은 칸을 비운다.
    CHECK(cooked.Read(bytes.View().Slice(0, bytes.Size() - 1)).Error() == ErrorCode::CorruptData);
    CHECK(cooked.Count(0) == 0);
}

TEST(Foliage_CellBoundsCoverPlants) {
    const Array<uint8> bytes = CookedBytes();
    CookedCell cooked;
    const Transform world(Quatd::Identity(), Vec3d(1000.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    ComponentBounds empty = cooked.cell.CalcBounds(world);
    CHECK(empty.origin == world.translation && empty.boxExtent == Vec3d(0.0, 0.0, 0.0));
    OneTypeSource source;
    CHECK(!cooked.cell.TryBoundsFromAssets(world, source, empty) && source.asked == 0);

    REQUIRE(cooked.Read(bytes.View()));
    // 메시를 모르면 식생의 자리만 담는다. x는 -50–300, y는 -300–50이다.
    const ComponentBounds places = cooked.cell.CalcBounds(world);
    CHECK((places.origin - Vec3d(1125.0, -125.0, 2.0)).Length() < 1.0e-3);
    CHECK((places.boxExtent - Vec3d(175.0, 175.0, 0.0)).Length() < 1.0e-3);

    // 타입 1은 메시 상자를 크기(1, 1.5, 2)로 키우고 90도 돌린 것을, 모르는 타입 3은 자리만 더한다.
    // 빈 타입 2는 묻지 않는다.
    ComponentBounds sized;
    REQUIRE(cooked.cell.TryBoundsFromAssets(world, source, sized));
    CHECK(source.asked == 2);
    const Vec3d low = sized.origin - sized.boxExtent;
    const Vec3d high = sized.origin + sized.boxExtent;
    CHECK((low - Vec3d(950.0, -310.0, 2.0)).Length() < 0.05);
    CHECK((high - Vec3d(1330.0, 50.0, 202.0)).Length() < 0.05);
}

#endif

} // namespace rocks::test::foliage_cooked_cell_data_tests_file
