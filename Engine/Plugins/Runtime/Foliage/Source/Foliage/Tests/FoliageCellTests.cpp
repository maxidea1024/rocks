// 칸 데이터의 시험(Docs/Design/Foliage 8.4절): 격자의 경계, 바꾸는 함수와 번호 규칙, 실패하면
// 그대로인지, 저장 형식의 왕복과 손상된 입력.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCellEditData.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <Foliage/Cells/FoliageEditDataFormat.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/NativeEditData.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_cell_tests_file {

namespace {

// 형식의 자리다: 마커 4, 판 2, 묶음 수 4, 다음 번호 4, 인스턴스 수 4, 열 깃발 1.
constexpr usize VersionOffset = 4;
constexpr usize BlockCountOffset = 6;
constexpr usize NextIdOffset = 10;
constexpr usize InstanceCountOffset = 14;
constexpr usize ColumnsOffset = 18;
constexpr usize IdOffset = 19;

FoliageInstance At(float x) noexcept {
    FoliageInstance instance;
    instance.position = Vector3<float>(x, -x, 2.0f);
    return instance;
}

SoftObjectRef<FoliageType> TypeRef(Allocator& allocator, uint64 id) noexcept {
    SoftObjectRef<FoliageType> type(allocator);
    CHECK(type.TryAssign(AssetId{Guid{0x464f4c49ull, id}}, StringView()));
    return type;
}

FoliageBaseRef BaseRef(Allocator& allocator, uint64 id, StringView path = "root") noexcept {
    FoliageBaseRef base(allocator);
    base.component.entity = Guid{0x42415345ull, id};
    CHECK(base.component.subPath.TryAssign(path));
    return base;
}

SoftEntityId VolumeRef(Allocator& allocator, uint64 id) noexcept {
    SoftEntityId volume(allocator);
    volume.entity = Guid{0x564f4cull, id};
    return volume;
}

// World 밖의 칸이다. 타입 하나와 인스턴스 셋(번호 1, 2, 3)을 갖는다.
struct CellRig {
    CellRig() noexcept {
        auto type = cell.FindOrAddType(TypeRef(allocator, 1));
        REQUIRE(type && type.Value() == 0);
        const FoliageInstance instances[] = {At(1.0f), At(2.0f), At(3.0f)};
        REQUIRE(cell.AddInstances(0, Span<const FoliageInstance>(instances), ids));
    }

    const Array<FoliageInstance>& Instances(usize block = 0) const noexcept {
        return cell.Blocks()[block].instances;
    }

    // 묶음의 번호가 expected와 같은지다.
    bool IdsAre(Span<const uint32> expected, usize block = 0) const noexcept {
        bool same = Instances(block).Size() == expected.Size();
        for (usize index = 0; same && index < expected.Size(); ++index) {
            same = Instances(block)[index].id == expected[index];
        }

        return same;
    }

    Array<uint8> Write() const noexcept {
        Array<uint8> bytes(FoliageAllocator());
        NativeEditDataWriter writer(bytes, NativeEditDataPurpose::LevelSave);
        CHECK(cell.WriteNativeEditData(writer));
        return bytes;
    }

    SystemAllocator allocator;
    FoliageCellComponent cell{allocator};
    Array<uint32> ids{FoliageAllocator()};
};

ErrorCode ReadError(Span<const uint8> bytes, usize blocks = 1, usize bases = 0,
                    usize volumes = 0) noexcept {
    auto read = FoliageEditDataFormat::TryRead(bytes, blocks, bases, volumes);
    return read ? ErrorCode::None : read.Error();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

void Patch32(Array<uint8>& bytes, usize offset, uint32 value) noexcept {
    REQUIRE(offset + 4 <= bytes.Size());
    for (usize index = 0; index < 4; ++index) {
        bytes[offset + index] = static_cast<uint8>(value >> (8 * index));
    }
}

} // namespace

TEST(Foliage_CellGridBoundaries) {
    const auto cellAt = [](double x, double y) noexcept {
        auto cell = FoliageCellGrid::CellAt(Vec3d(x, y, 99999.0), 12800);
        CHECK(cell);
        return cell ? cell.Value() : IntVec2(NumericLimits<int32>::Max(), 0);
    };
    CHECK(cellAt(0.0, 0.0) == IntVec2(0, 0));
    CHECK(cellAt(12799.99, 12800.0) == IntVec2(0, 1));
    CHECK(cellAt(-0.01, -12800.0) == IntVec2(-1, -1));
    CHECK(cellAt(-12800.01, 25600.0) == IntVec2(-2, 2));
    CHECK(FoliageCellGrid::Center(IntVec2(0, -1), 12800) == Vec3d(6400.0, -6400.0, 0.0));
    CHECK(!FoliageCellGrid::CellAt(Vec3d(0.0, 0.0, 0.0), 0));
    CHECK(!FoliageCellGrid::CellAt(Vec3d(platform::PlatformMath::Infinity<double>(), 0.0, 0.0),
                                   12800));
    auto far = FoliageCellGrid::CellAt(Vec3d(1.0e18, 0.0, 0.0), 1600);
    CHECK(!far && far.Error() == ErrorCode::CapacityExceeded);
}

TEST(Foliage_CellTypesAndBasesAreShared) {
    CellRig rig;
    CHECK(rig.cell.FindOrAddType(TypeRef(rig.allocator, 1)).Value() == 0);
    auto second = rig.cell.FindOrAddType(TypeRef(rig.allocator, 2));
    CHECK(second && second.Value() == 1);
    CHECK(rig.cell.Types().Size() == 2 && rig.cell.Blocks().Size() == 2);
    CHECK(rig.cell.FindOrAddType(SoftObjectRef<FoliageType>(rig.allocator)).Error() ==
          ErrorCode::InvalidArgument);

    FoliageBaseRef rock = BaseRef(rig.allocator, 1);
    CHECK(rig.cell.FindOrAddBase(rock).Value() == 0);
    CHECK(rig.cell.FindOrAddBase(rock).Value() == 0);
    // 같은 컴포넌트라도 변환이 다르면 다른 번호다. 앞의 것은 그대로다.
    rock.worldTransform.translation = Vec3d(5.0, 0.0, 0.0);
    CHECK(rig.cell.FindOrAddBase(rock).Value() == 1);
    CHECK(rig.cell.Bases()[0].worldTransform.translation == Vec3d(0.0, 0.0, 0.0));
    rock.worldTransform.scale = Vec3d(1.0, 1.0, 2.0);
    CHECK(rig.cell.FindOrAddBase(rock).Value() == 2);
    // 옛 식생을 맞춘 뒤에는 앞의 번호를 준다.
    const uint64 before = rig.cell.BasesRevision();
    REQUIRE(rig.cell.SetBase(0, rock));
    CHECK(rig.cell.BasesRevision() > before);
    CHECK(rig.cell.Bases()[0].worldTransform.translation == Vec3d(5.0, 0.0, 0.0));
    CHECK(rig.cell.FindOrAddBase(rock).Value() == 0);
    CHECK(rig.cell.FindOrAddBase(BaseRef(rig.allocator, 1, "other")).Value() == 3);
    CHECK(rig.cell.FindOrAddBase(FoliageBaseRef(rig.allocator)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!rig.cell.SetBase(4, rock));

    // 비운 줄은 자리를 지키고 다시 쓰이지 않는다.
    REQUIRE(rig.cell.SetBase(3, FoliageBaseRef(rig.allocator)));
    CHECK(rig.cell.Bases().Size() == 4 && rig.cell.Bases()[3].component.IsNull());
    CHECK(rig.cell.FindOrAddBase(BaseRef(rig.allocator, 1, "other")).Value() == 4);
}

TEST(Foliage_CellNeverReusesInstanceIds) {
    CellRig rig;
    CHECK(rig.IdsAre(Span<const uint32>({1, 2, 3})) && rig.ids.Size() == 3 && rig.ids[2] == 3);
    // 순서와 상관없이 지우고, 남은 것의 순서를 지킨다.
    REQUIRE(rig.cell.RemoveInstances(0, Span<const uint32>({3, 1})));
    CHECK(rig.IdsAre(Span<const uint32>({2})));
    const FoliageInstance added = At(4.0f);
    REQUIRE(rig.cell.AddInstances(0, Span<const FoliageInstance>(&added, 1), rig.ids));
    CHECK(rig.IdsAre(Span<const uint32>({2, 4})));

    // 모두 지운 칸을 저장했다 읽어도 번호를 이어 간다.
    REQUIRE(rig.cell.RemoveInstances(0, Span<const uint32>({2, 4})));
    const Array<uint8> bytes = rig.Write();
    CHECK(!bytes.IsEmpty());
    CellRig loaded;
    NativeEditDataReader reader(bytes.View(), NativeEditDataPurpose::LevelSave);
    REQUIRE(loaded.cell.ReadNativeEditData(reader));
    CHECK(loaded.Instances().IsEmpty());
    REQUIRE(loaded.cell.AddInstances(0, Span<const FoliageInstance>(&added, 1), loaded.ids));
    CHECK(loaded.IdsAre(Span<const uint32>({5})));
}

TEST(Foliage_CellEditFailuresChangeNothing) {
    CellRig rig;
    const Array<uint8> before = rig.Write();
    const uint64 revision = rig.cell.Blocks()[0].revision;
    const FoliageInstance good = At(9.0f);
    FoliageInstance bad = good;
    bad.zOffset = platform::PlatformMath::QuietNaN<float>();
    FoliageInstance unknownBase = good;
    unknownBase.base = 0;
    FoliageInstance unknownFlag = good;
    unknownFlag.flags = 1u << 31;
    FoliageInstance longRotation = good;
    longRotation.rotation = Quaternion<float>(0.0f, 0.0f, 1.0f, 1.0f);
    for (const FoliageInstance& wrong : {bad, unknownBase, unknownFlag, longRotation}) {
        const FoliageInstance pair[] = {good, wrong};
        CHECK(rig.cell.AddInstances(0, Span<const FoliageInstance>(pair), rig.ids).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(!rig.cell.AddInstances(1, Span<const FoliageInstance>(&good, 1), rig.ids));
    CHECK(rig.cell.RemoveInstances(0, Span<const uint32>({1, 7})).Error() == ErrorCode::NotFound);
    CHECK(rig.cell.RemoveInstances(0, Span<const uint32>({2, 2})).Error() ==
          ErrorCode::InvalidArgument);
    FoliageInstance moved = At(20.0f);
    moved.id = 2;
    FoliageInstance missing = At(21.0f);
    missing.id = 8;
    const FoliageInstance changes[] = {moved, missing};
    CHECK(rig.cell.SetInstances(0, Span<const FoliageInstance>(changes)).Error() ==
          ErrorCode::NotFound);
    // 이미 있는 번호와 준 적이 없는 번호는 되살리지 못한다.
    CHECK(rig.cell.RestoreInstances(0, Span<const FoliageInstance>(&moved, 1)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(rig.cell.RestoreInstances(0, Span<const FoliageInstance>(&missing, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.ids.Size() == 3 && rig.cell.Blocks()[0].revision == revision);
    CHECK(SameBytes(rig.Write().View(), before.View()));
}

TEST(Foliage_CellSetAndRestoreInstances) {
    CellRig rig;
    const uint64 revision = rig.cell.Blocks()[0].revision;
    FoliageInstance moved = At(20.0f);
    moved.id = 2;
    REQUIRE(rig.cell.SetInstances(0, Span<const FoliageInstance>(&moved, 1)));
    CHECK(rig.Instances()[1] == moved && rig.cell.Blocks()[0].revision > revision);
    const Array<uint8> before = rig.Write();

    const FoliageInstance kept[] = {rig.Instances()[0], rig.Instances()[2]};
    REQUIRE(rig.cell.RemoveInstances(0, Span<const uint32>({1, 3})));
    REQUIRE(rig.cell.RestoreInstances(0, Span<const FoliageInstance>(kept)));
    CHECK(SameBytes(rig.Write().View(), before.View()));
}

TEST(Foliage_CellRemovesUnusedTypesAndBases) {
    CellRig rig;
    REQUIRE(rig.cell.FindOrAddType(TypeRef(rig.allocator, 2)));
    REQUIRE(rig.cell.FindOrAddType(TypeRef(rig.allocator, 3)));
    REQUIRE(rig.cell.FindOrAddBase(BaseRef(rig.allocator, 1)));
    REQUIRE(rig.cell.FindOrAddBase(BaseRef(rig.allocator, 2)));
    FoliageInstance based = At(5.0f);
    based.base = 1;
    REQUIRE(rig.cell.AddInstances(2, Span<const FoliageInstance>(&based, 1), rig.ids));
    const Array<uint8> before = rig.Write();
    const uint64 grass = rig.cell.BlockRevision(0);
    FoliageCellEditData data;
    REQUIRE(rig.cell.CopyEditData(data));
    CHECK(!data.IsEmpty() && data.ByteSize() >= 4 * sizeof(FoliageInstance));
    auto removed = data.RemoveUnused();
    // 타입 2와 바닥 1이다.
    CHECK(removed && removed.Value() == 2);
    // 사본을 정리한 것이라 칸은 그대로다.
    CHECK(SameBytes(rig.Write().View(), before.View()));
    auto again = data.RemoveUnused();
    CHECK(again && again.Value() == 0);

    REQUIRE(rig.cell.SwapEditData(data));
    REQUIRE(rig.cell.Types().Size() == 2 && rig.cell.Blocks().Size() == 2);
    CHECK(rig.cell.Types()[1] == TypeRef(rig.allocator, 3) && rig.Instances(1).Size() == 1);
    REQUIRE(rig.cell.Bases().Size() == 1);
    CHECK(rig.cell.Bases()[0].component.entity.low == 2 && rig.Instances(1)[0].base == 0);
    CHECK(rig.cell.BlockRevision(0) > grass && rig.cell.Blocks()[0].nextId == 4);
}

// 자리·회전·크기만 해시에 들고, 되돌리면 같은 값이다. 바닥과 깃발은 들지 않는다.
TEST(Foliage_CellPlacementHash) {
    CellRig rig;
    const ContentHash base = rig.cell.PlacementHash(0);
    CHECK(rig.cell.PlacementHash(0) == base);
    const auto change = [&rig](auto&& edit) noexcept {
        FoliageInstance plant = rig.Instances()[1];
        edit(plant);
        CHECK(rig.cell.SetInstances(0, Span<const FoliageInstance>(&plant, 1)));
        return rig.cell.PlacementHash(0);
    };
    CHECK(change([](FoliageInstance& plant) noexcept { plant.position.x += 1.0f; }) != base);
    CHECK(change([](FoliageInstance& plant) noexcept { plant.position.x -= 1.0f; }) == base);
    CHECK(change([](FoliageInstance& plant) noexcept { plant.scale.z = 2.0f; }) != base);
    CHECK(change([](FoliageInstance& plant) noexcept { plant.scale.z = 1.0f; }) == base);
    REQUIRE(rig.cell.FindOrAddBase(BaseRef(rig.allocator, 1)));
    CHECK(change([](FoliageInstance& plant) noexcept { plant.base = 0; }) == base);

    const uint32 removed = 2;
    REQUIRE(rig.cell.RemoveInstances(0, Span<const uint32>(&removed, 1)));
    CHECK(rig.cell.PlacementHash(0) != base);

    // 식생이 없는 묶음과 표 밖은 같다.
    REQUIRE(rig.cell.FindOrAddType(TypeRef(rig.allocator, 2)));
    CHECK(rig.cell.PlacementHash(1) == rig.cell.PlacementHash(9));
    CHECK(rig.cell.PlacementHash(1) != rig.cell.PlacementHash(0));
    CHECK(rig.cell.DuplicateNumber(0) == 0 && rig.cell.DuplicateNumber(1) == 0);
    CHECK(rig.cell.DuplicateNumber(9) == 0);
}

// 번호는 처음 넣은 차례다. 지운 볼륨의 줄은 비고 번호는 다시 쓰지 않는다. 바닥 표는 바뀌지 않는다.
TEST(Foliage_CellVolumesKeepTheirNumbers) {
    CellRig rig;
    CHECK(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, 1)).Value() == 0);
    CHECK(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, 2)).Value() == 1);
    CHECK(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, 1)).Value() == 0);
    const SoftEntityId none(rig.allocator);
    CHECK(rig.cell.FindOrAddVolume(none).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.cell.SetVolume(2, none).Error() == ErrorCode::InvalidArgument);

    FoliageInstance grown = At(5.0f);
    grown.volume = 2;
    CHECK(rig.cell.AddInstances(0, Span<const FoliageInstance>(&grown, 1), rig.ids).Error() ==
          ErrorCode::InvalidArgument);
    grown.volume = 1;
    CHECK(rig.cell.AddInstances(0, Span<const FoliageInstance>(&grown, 1), rig.ids));

    const uint64 bases = rig.cell.BasesRevision();
    REQUIRE(rig.cell.SetVolume(0, none));
    CHECK(rig.cell.Volumes().Size() == 2 && rig.cell.Volumes()[0].IsNull());
    CHECK(rig.cell.BasesRevision() == bases);
    CHECK(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, 1)).Value() == 2);
}

// 아무도 가리키지 않는 줄을 빼고, 없어진 볼륨의 식생은 손으로 놓은 것이 된다.
TEST(Foliage_CellRemovesUnusedVolumes) {
    CellRig rig;
    FoliageInstance plants[3] = {At(5.0f), At(6.0f), At(7.0f)};
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, index + 1)));
    }

    plants[0].volume = 1;
    plants[1].volume = 2;
    plants[2].volume = 3;
    REQUIRE(rig.cell.AddInstances(0, Span<const FoliageInstance>(plants), rig.ids));
    FoliageCellEditData data;
    REQUIRE(rig.cell.CopyEditData(data) && data.volumes.Size() == 4);
    const bool isGone[] = {false, false, true, false};
    data.ForgetVolumes(Span<const bool>(isGone));
    auto removed = data.RemoveUnused();
    CHECK(removed && removed.Value() == 2);
    REQUIRE(rig.cell.SwapEditData(data));
    REQUIRE(rig.cell.Volumes().Size() == 2);
    CHECK(rig.cell.Volumes()[0].entity.low == 2 && rig.cell.Volumes()[1].entity.low == 4);
    CHECK(rig.Instances()[0].volume == FoliageInstance::NoVolume);
    CHECK(rig.Instances()[3].volume == 0 && rig.Instances()[5].volume == 1);
    CHECK(rig.Instances()[4].volume == FoliageInstance::NoVolume);

    // 되돌리면 표와 번호가 함께 돌아온다.
    REQUIRE(rig.cell.SwapEditData(data));
    CHECK(rig.cell.Volumes().Size() == 4 && rig.Instances()[4].volume == 2);
}

// 맞바꾼 뒤에 늘어난 타입과 번호는 되돌리고 다시 해도 남는다.
TEST(Foliage_CellSwapKeepsLaterChanges) {
    CellRig rig;
    REQUIRE(rig.cell.FindOrAddType(TypeRef(rig.allocator, 2)));
    const Array<uint8> before = rig.Write();
    FoliageCellEditData data;
    REQUIRE(rig.cell.CopyEditData(data) && data.RemoveUnused());
    REQUIRE(rig.cell.SwapEditData(data));
    auto added = rig.cell.FindOrAddType(TypeRef(rig.allocator, 5));
    REQUIRE(added && added.Value() == 1);
    const FoliageInstance plant = At(9.0f);
    Array<uint32> ids(rig.allocator);
    REQUIRE(rig.cell.AddInstances(1, Span<const FoliageInstance>(&plant, 1), ids));
    const Array<uint8> after = rig.Write();

    REQUIRE(rig.cell.SwapEditData(data));
    CHECK(SameBytes(rig.Write().View(), before.View()));
    REQUIRE(rig.cell.SwapEditData(data));
    CHECK(SameBytes(rig.Write().View(), after.View()));

    // 타입과 묶음의 수가 다르면 맞바꾸지 않는다.
    REQUIRE(data.blocks.TryPopBack());
    CHECK(rig.cell.SwapEditData(data).Error() == ErrorCode::InvalidArgument);
    CHECK(data.RemoveUnused().Error() == ErrorCode::InvalidArgument);
    CHECK(SameBytes(rig.Write().View(), after.View()));
}

TEST(Foliage_EditDataRoundTripIsStable) {
    CellRig rig;
    REQUIRE(rig.cell.FindOrAddBase(BaseRef(rig.allocator, 1)));
    REQUIRE(rig.cell.FindOrAddType(TypeRef(rig.allocator, 2)));
    FoliageInstance full = At(7.5f);
    full.rotation = Quaternion<float>(0.0f, 0.0f, 1.0f, 0.0f);
    full.preAlignRotation = Quaternion<float>(1.0f, 0.0f, 0.0f, 0.0f);
    full.scale = Vector3<float>(0.5f, 1.5f, 2.5f);
    full.zOffset = -3.0f;
    full.flags = FoliageInstance::KnownFlags;
    full.base = 0;
    REQUIRE(rig.cell.AddInstances(1, Span<const FoliageInstance>(&full, 1), rig.ids));
    const Array<uint8> bytes = rig.Write();
    CHECK(bytes.Size() == 10 + 2 * 9 + 4 * FoliageEditDataFormat::InstanceBytes);
    auto read = FoliageEditDataFormat::TryRead(bytes.View(), 2, 1, 0);
    REQUIRE(read && read.Value().Size() == 2);
    full.id = 1;
    CHECK(read.Value()[1].instances[0] == full && read.Value()[0].nextId == 4);
    Array<uint8> again(FoliageAllocator());
    REQUIRE(FoliageEditDataFormat::TryWrite(read.Value().View(), again));
    CHECK(SameBytes(again.View(), bytes.View()));
}

// 볼륨이 심은 것이 있는 묶음에만 볼륨의 열이 있다.
TEST(Foliage_EditDataKeepsVolumes) {
    CellRig rig;
    REQUIRE(rig.cell.FindOrAddType(TypeRef(rig.allocator, 2)));
    REQUIRE(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, 1)));
    REQUIRE(rig.cell.FindOrAddVolume(VolumeRef(rig.allocator, 2)));
    FoliageInstance plants[2] = {At(5.0f), At(6.0f)};
    plants[0].volume = 1;
    REQUIRE(rig.cell.AddInstances(1, Span<const FoliageInstance>(plants), rig.ids));
    const Array<uint8> bytes = rig.Write();
    CHECK(bytes.Size() == 10 + 2 * 9 + 5 * FoliageEditDataFormat::InstanceBytes +
                              2 * FoliageEditDataFormat::VolumeBytes);
    CHECK(bytes[ColumnsOffset] == 0);
    auto read = FoliageEditDataFormat::TryRead(bytes.View(), 2, 0, 2);
    REQUIRE(read);
    CHECK(read.Value()[1].instances[0].volume == 1);
    CHECK(read.Value()[1].instances[1].volume == FoliageInstance::NoVolume);
    CHECK(read.Value()[0].instances[0].volume == FoliageInstance::NoVolume);
    Array<uint8> again(FoliageAllocator());
    REQUIRE(FoliageEditDataFormat::TryWrite(read.Value().View(), again));
    CHECK(SameBytes(again.View(), bytes.View()));
    // 볼륨 표보다 큰 번호는 손상된 것이다.
    CHECK(ReadError(bytes.View(), 2, 0, 1) == ErrorCode::CorruptData);
}

// 판 1에는 열 깃발이 없다. 모두 손으로 놓은 것으로 읽고, 저장하면 새 판이 된다.
TEST(Foliage_EditDataReadsVersionOne) {
    CellRig rig;
    const Array<uint8> now = rig.Write();
    REQUIRE(now.Size() > ColumnsOffset);
    Array<uint8> old(FoliageAllocator());
    REQUIRE(old.TryAppend(now.View().Slice(0, ColumnsOffset)));
    REQUIRE(old.TryAppend(now.View().Slice(ColumnsOffset + 1, now.Size() - ColumnsOffset - 1)));
    old[VersionOffset] = 1;
    auto read = FoliageEditDataFormat::TryRead(old.View(), 1, 0, 0);
    REQUIRE(read && read.Value()[0].instances.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(read.Value()[0].instances[index] == rig.Instances()[index]);
    }

    Array<uint8> again(FoliageAllocator());
    REQUIRE(FoliageEditDataFormat::TryWrite(read.Value().View(), again));
    CHECK(SameBytes(again.View(), now.View()));
    CHECK(ReadError(old.View().Slice(0, old.Size() - 1)) == ErrorCode::CorruptData);
}

TEST(Foliage_EditDataRejectsDamagedBytes) {
    CellRig rig;
    const Array<uint8> good = rig.Write();
    REQUIRE(ReadError(good.View()) == ErrorCode::None);
    for (usize size = 0; size < good.Size(); ++size) {
        CHECK(ReadError(good.View().Slice(0, size)) == ErrorCode::CorruptData);
    }

    CHECK(ReadError(good.View(), 2) == ErrorCode::CorruptData);
    const auto patched = [&good](usize offset, uint32 value) noexcept {
        Array<uint8> bytes(FoliageAllocator());
        CHECK(bytes.TryAppend(good.View()));
        Patch32(bytes, offset, value);
        return ReadError(bytes.View());
    };
    CHECK(patched(0, 0) == ErrorCode::CorruptData);
    CHECK(patched(BlockCountOffset, 0xffffffffu) == ErrorCode::CorruptData);
    CHECK(patched(InstanceCountOffset, 0xffffffffu) == ErrorCode::CorruptData);
    CHECK(patched(InstanceCountOffset, 2) == ErrorCode::CorruptData);
    CHECK(patched(NextIdOffset, 0) == ErrorCode::CorruptData);
    // 다음 번호는 마지막 번호보다 커야 한다.
    CHECK(patched(NextIdOffset, 3) == ErrorCode::CorruptData);
    CHECK(patched(IdOffset, 0) == ErrorCode::CorruptData);
    CHECK(patched(IdOffset, 2) == ErrorCode::CorruptData);
    // 첫 인스턴스의 x를 NaN으로 바꾼다(번호 셋 뒤).
    CHECK(patched(IdOffset + 12, 0x7fc00000u) == ErrorCode::CorruptData);

    // 모르는 열 깃발과, 열이 없는데 있다고 한 깃발이다.
    for (const uint8 columns : {uint8{2}, FoliageEditDataFormat::HasVolumes}) {
        Array<uint8> bytes(FoliageAllocator());
        REQUIRE(bytes.TryAppend(good.View()));
        bytes[ColumnsOffset] = columns;
        CHECK(ReadError(bytes.View()) == ErrorCode::CorruptData);
    }

    Array<uint8> longer(FoliageAllocator());
    REQUIRE(longer.TryAppend(good.View()) && longer.TryPushBack(0));
    CHECK(ReadError(longer.View()) == ErrorCode::CorruptData);
    longer[VersionOffset] = static_cast<uint8>(FoliageEditDataFormat::Version + 1);
    CHECK(ReadError(longer.View()) == ErrorCode::Unsupported);
}

// 손상된 행과, 타입이 있는데 0 byte인 행은 묶음을 비우고 거부한다. 타입이 없는 칸은 아무것도 쓰지
// 않는다.
TEST(Foliage_CellReadFailureLeavesNoInstances) {
    CellRig rig;
    const uint8 broken[] = {1, 2, 3};
    NativeEditDataReader brokenReader{Span<const uint8>(broken), NativeEditDataPurpose::LevelSave};
    CHECK(rig.cell.ReadNativeEditData(brokenReader).Error() == ErrorCode::CorruptData);
    CHECK(rig.cell.Blocks().IsEmpty());
    // 등록하기 전이라 묶음이 없어도 타입 수만큼 빈 묶음을 쓴다.
    CHECK(ReadError(rig.Write().View()) == ErrorCode::None);
    NativeEditDataReader emptyReader{Span<const uint8>(), NativeEditDataPurpose::LevelSave};
    CHECK(rig.cell.ReadNativeEditData(emptyReader).Error() == ErrorCode::CorruptData);

    SystemAllocator allocator;
    FoliageCellComponent fresh(allocator);
    CHECK(fresh.ReadNativeEditData(emptyReader));
    Array<uint8> bytes(FoliageAllocator());
    NativeEditDataWriter writer(bytes, NativeEditDataPurpose::LevelSave);
    CHECK(fresh.WriteNativeEditData(writer) && bytes.IsEmpty());
}

} // namespace rocks::test::foliage_cell_tests_file

#endif
