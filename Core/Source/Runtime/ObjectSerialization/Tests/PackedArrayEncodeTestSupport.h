#pragma once

#include <Core/Containers/OrderedMap.h>
#include <Object/NetContainers.h>

#include "PackedArrayTestSupport.h"

// 묶음 배열 쓰기 시험의 타입이다(Docs/Design/PackedStructArray.ko.md 4.1절). 읽기 시험의 타입과
// 달리 원소가 지정 조건을 모두 만족하고 필드에 Packed가 있다.
namespace packed_encode_fixture {

using namespace packed_array_fixture;

struct Cell {
    double x = 1.0;
    double y = 2.0;
    double z = 3.0;
};

// 값 사이에 빈 byte가 없어 배열 전체가 한 구간이다.
struct Tile {
    Cell at;
    double angle = 4.0;
};

// 복사하는 잎과 멤버 함수로 쓰는 잎이 섞이고 빈 byte도 있다.
struct Mark {
    float x = 1.0f;
    bool on = true;
    uint8 small = 2;
    int32 wide = -3;
    uint32 tint = 4;
    TextureGroup group = TextureGroup::EightBitData;
    Plate plate;
    uint64 mask = 5;
};

struct Layer {
    explicit Layer(Allocator& allocator) noexcept : tiles(allocator) {
    }

    Array<Tile> tiles;
};

// 통째로만 저장하는 struct다(TypeFlags::Atomic).
struct Seal {
    explicit Seal(Allocator& allocator) noexcept : tiles(allocator) {
    }

    Array<Tile> tiles;
};

struct Board final : Object {
    explicit Board(Allocator& allocator) noexcept
        : tiles(allocator), loose(allocator), marks(allocator), layer(allocator), seal(allocator),
          layers(allocator), shared(allocator), listed(allocator), groups(allocator) {
        for (uint32 index = 0; index < DefaultTiles; ++index) {
            Tile tile;
            tile.angle = static_cast<double>(index);
            defaultsOk = defaultsOk && tiles.TryPushBack(tile) && loose.TryPushBack(tile) &&
                         layer.tiles.TryPushBack(tile) && seal.tiles.TryPushBack(tile);
        }

        if (DefaultTiles != 0) {
            Layer group(allocator);
            defaultsOk = defaultsOk && group.tiles.TryPushBack(Tile{}) &&
                         groups.Insert(DefaultGroup, Move(group));
        }
    }

    // 생성자가 채우는 원소 수다. 클래스 기본값이 비어 있지 않은 경우를 만든다.
    static inline uint32 DefaultTiles = 0;
    // 기본값이 있을 때 groups에 드는 키다.
    static constexpr uint32 DefaultGroup = 7;
    bool defaultsOk = true;
    Array<Tile> tiles;
    // tiles와 같지만 지정하지 않았다.
    Array<Tile> loose;
    Array<Mark> marks;
    Layer layer;
    Seal seal;
    Array<Layer> layers;
    // 원소 단위로 복제하는 컨테이너도 저장은 배열과 같다.
    NetArray<Tile> shared;
    NetList<Tile> listed;
    OrderedMap<uint32, Layer> groups;
};

constexpr TypeId BoardId{0x50454b, 1};
constexpr TypeId CellId{0x50454b, 2};
constexpr TypeId TileId{0x50454b, 3};
constexpr TypeId MarkId{0x50454b, 4};
constexpr TypeId LayerId{0x50454b, 5};
constexpr TypeId SealId{0x50454b, 6};

constexpr Guid CellXId{0x504546, 1};
constexpr Guid CellYId{0x504546, 2};
constexpr Guid CellZId{0x504546, 3};
constexpr Guid AtId{0x504546, 4};
constexpr Guid AngleId{0x504546, 5};
constexpr Guid MarkXId{0x504546, 6};
constexpr Guid MarkOnId{0x504546, 7};
constexpr Guid MarkSmallId{0x504546, 8};
constexpr Guid MarkWideId{0x504546, 9};
constexpr Guid MarkTintId{0x504546, 10};
constexpr Guid MarkGroupId{0x504546, 11};
constexpr Guid MarkPlateId{0x504546, 12};
constexpr Guid MarkMaskId{0x504546, 13};
constexpr Guid LayerTilesId{0x504546, 14};
constexpr Guid SealTilesId{0x504546, 15};
constexpr Guid TilesId{0x504546, 16};
constexpr Guid LooseId{0x504546, 17};
constexpr Guid MarksId{0x504546, 18};
constexpr Guid LayerFieldId{0x504546, 19};
constexpr Guid SealFieldId{0x504546, 20};
constexpr Guid LayersId{0x504546, 21};
constexpr Guid SharedId{0x504546, 22};
constexpr Guid ListedId{0x504546, 23};
constexpr Guid GroupsId{0x504546, 24};

constexpr uint32 MarkLimit = 8;
constexpr FieldFlags PackedSaveGame = static_cast<FieldFlags>(
    static_cast<uint32>(FieldFlags::Packed) | static_cast<uint32>(FieldFlags::SaveGame));

} // namespace packed_encode_fixture

namespace rocks {

template <>
struct GeneratedType<packed_encode_fixture::Cell> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_encode_fixture::CellId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_encode_fixture;
        // 세이브게임 필터가 뒤쪽 멤버만 빼게 한다.
        static const FieldSchema fields[] = {
            Scalar(CellXId, "x", ValueKind::Float64, {}, FieldFlags::SaveGame),
            Scalar(CellYId, "y", ValueKind::Float64), Scalar(CellZId, "z", ValueKind::Float64)};
        static const TypeSchema schema{Id(), 1, fields, {"Cell", 4}};
        return schema;
    }

    static void Trace(const packed_encode_fixture::Cell&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_encode_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Cell, &Cell::x>(CellXId),
            detail::StructFieldOps<Cell, &Cell::y>(CellYId),
            detail::StructFieldOps<Cell, &Cell::z>(CellZId)};
        return MakeStructOps<Cell>(fields);
    }
};

template <>
struct GeneratedType<packed_encode_fixture::Tile> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_encode_fixture::TileId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_encode_fixture;
        static const FieldSchema fields[] = {
            Scalar(AtId, "at", ValueKind::Struct, CellId, FieldFlags::SaveGame),
            Scalar(AngleId, "angle", ValueKind::Float64)};
        static const TypeSchema schema{Id(), 1, fields, {"Tile", 4}};
        return schema;
    }

    static void Trace(const packed_encode_fixture::Tile&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_encode_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Tile, &Tile::at>(AtId),
            detail::StructFieldOps<Tile, &Tile::angle>(AngleId)};
        return MakeStructOps<Tile>(fields);
    }
};

template <>
struct GeneratedType<packed_encode_fixture::Mark> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_encode_fixture::MarkId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_encode_fixture;
        static const FieldSchema fields[] = {
            Scalar(MarkXId, "x", ValueKind::Float32),
            Scalar(MarkOnId, "on", ValueKind::Bool),
            Scalar(MarkSmallId, "small", ValueKind::UInt8),
            Scalar(MarkWideId, "wide", ValueKind::Int32),
            Scalar(MarkTintId, "tint", ValueKind::UInt32),
            Scalar(MarkGroupId, "group", ValueKind::Enum, TypeIdOf<TextureGroup>()),
            Scalar(MarkPlateId, "plate", ValueKind::Struct, PlateId),
            Scalar(MarkMaskId, "mask", ValueKind::UInt64)};
        static const TypeSchema schema{Id(), 1, fields, {"Mark", 4}};
        return schema;
    }

    static void Trace(const packed_encode_fixture::Mark&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_encode_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Mark, &Mark::x>(MarkXId),
            detail::StructFieldOps<Mark, &Mark::on>(MarkOnId),
            detail::StructFieldOps<Mark, &Mark::small>(MarkSmallId),
            detail::StructFieldOps<Mark, &Mark::wide>(MarkWideId),
            detail::StructFieldOps<Mark, &Mark::tint>(MarkTintId),
            detail::StructFieldOps<Mark, &Mark::group>(MarkGroupId),
            detail::StructFieldOps<Mark, &Mark::plate>(MarkPlateId),
            detail::StructFieldOps<Mark, &Mark::mask>(MarkMaskId)};
        return MakeStructOps<Mark>(fields);
    }
};

template <>
struct GeneratedType<packed_encode_fixture::Layer> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_encode_fixture::LayerId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_encode_fixture;
        static const FieldSchema fields[] = {StructArray(LayerTilesId, "tiles", TileId,
                                                         ValueKind::Array, DefaultMaxElements,
                                                         FieldFlags::Packed)};
        static const TypeSchema schema{Id(), 1, fields, {"Layer", 5}};
        return schema;
    }

    static void Trace(const packed_encode_fixture::Layer&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_encode_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Layer, &Layer::tiles>(LayerTilesId)};
        return MakeStructOps<Layer>(fields);
    }
};

template <>
struct GeneratedType<packed_encode_fixture::Seal> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_encode_fixture::SealId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_encode_fixture;
        static const FieldSchema fields[] = {StructArray(SealTilesId, "tiles", TileId,
                                                         ValueKind::Array, DefaultMaxElements,
                                                         FieldFlags::Packed)};
        static const TypeSchema schema{Id(),        1,  fields,
                                       {"Seal", 4}, {}, static_cast<uint32>(TypeFlags::Atomic)};
        return schema;
    }

    static void Trace(const packed_encode_fixture::Seal&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_encode_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Seal, &Seal::tiles>(SealTilesId)};
        return MakeStructOps<Seal>(fields);
    }
};

template <>
struct GeneratedType<packed_encode_fixture::Board> {
    static constexpr TypeId Id() noexcept {
        return packed_encode_fixture::BoardId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_encode_fixture;
        static const FieldSchema fields[] = {
            StructArray(TilesId, "tiles", TileId, ValueKind::Array, DefaultMaxElements,
                        PackedSaveGame),
            StructArray(LooseId, "loose", TileId),
            StructArray(MarksId, "marks", MarkId, ValueKind::Array, MarkLimit, FieldFlags::Packed),
            Scalar(LayerFieldId, "layer", ValueKind::Struct, LayerId),
            Scalar(SealFieldId, "seal", ValueKind::Struct, SealId, FieldFlags::SaveGame),
            StructArray(LayersId, "layers", LayerId),
            StructArray(SharedId, "shared", TileId, ValueKind::Array, DefaultMaxElements,
                        FieldFlags::Packed),
            StructArray(ListedId, "listed", TileId, ValueKind::Array, DefaultMaxElements,
                        FieldFlags::Packed),
            StructMap(GroupsId, "groups", LayerId)};
        static const TypeSchema schema{Id(), 1, fields, {"Board", 5}};
        return schema;
    }

    static RuntimeTypeOps Ops() noexcept {
        using namespace packed_encode_fixture;
        static const RuntimeFieldOps fields[] = {
            ClassCodecField<&Board::tiles>(TilesId, NativeTypeKey<Tile>()),
            ClassCodecField<&Board::loose>(LooseId, NativeTypeKey<Tile>()),
            ClassCodecField<&Board::marks>(MarksId, NativeTypeKey<Mark>()),
            ClassCodecField<&Board::layer>(LayerFieldId, NativeTypeKey<Layer>()),
            ClassCodecField<&Board::seal>(SealFieldId, NativeTypeKey<Seal>()),
            ClassCodecField<&Board::layers>(LayersId, NativeTypeKey<Layer>()),
            ClassCodecField<&Board::shared>(SharedId, NativeTypeKey<Tile>()),
            ClassCodecField<&Board::listed>(ListedId, NativeTypeKey<Tile>()),
            ClassCodecField<&Board::groups>(GroupsId, NativeTypeKey<Layer>())};
        auto ops = MakeRuntimeTypeOps<Board>();
        ops.fields = fields;
        ops.completeFieldLayout = true;
        // 함수표가 생성 코덱과 같은 함수를 쓴다. 클래스 기본값 레코드를 만들 수 있다.
        ops.generatedFieldCodecs = true;
        return ops;
    }
};

} // namespace rocks

namespace packed_encode_fixture {

// Board와 그 struct까지 등록한 TypeRegistry다. 생성자가 채우는 원소 수를 정하고 끝날 때 되돌린다.
class BoardFixture {
public:
    explicit BoardFixture(Allocator& allocator, uint32 defaultTiles = 0) noexcept
        : base(allocator) {
        Board::DefaultTiles = defaultTiles;
        ModuleRegistration& to = base.registration;
        ok = base.ok &&
             to.RegisterStructIfAbsent(GeneratedType<Cell>::Schema(), GeneratedType<Cell>::Ops()) &&
             to.RegisterStructIfAbsent(GeneratedType<Tile>::Schema(), GeneratedType<Tile>::Ops()) &&
             to.RegisterStructIfAbsent(GeneratedType<Mark>::Schema(), GeneratedType<Mark>::Ops()) &&
             to.RegisterStructIfAbsent(GeneratedType<Layer>::Schema(),
                                       GeneratedType<Layer>::Ops()) &&
             to.RegisterStructIfAbsent(GeneratedType<Seal>::Schema(), GeneratedType<Seal>::Ops()) &&
             to.RegisterIfAbsent(GeneratedType<Board>::Schema(), GeneratedType<Board>::Ops());
    }

    ~BoardFixture() {
        Board::DefaultTiles = 0;
    }

    bool Close() noexcept {
        return base.Close();
    }

    Fixture base;
    bool ok = false;
};

// Board 하나를 만들어 edit로 값을 바꾼 뒤 use(objects, handle)를 부른다. 모든 단계가 성공하고
// 남은 객체가 없으면 참이다.
template <class Edit, class Use>
bool WithBoard(Allocator& allocator, BoardFixture& fixture, Edit&& edit, Use&& use) noexcept {
    ObjectRegistry objects(allocator, fixture.base.types, {0x50454b, 1});
    bool ok = false;
    {
        auto created = objects.NewObject<Board>(objects.OwnerAccess(), BoardId);
        if (created) {
            {
                auto borrowed =
                    objects.Resolve<Board>(objects.OwnerAccess(), created.Value().Handle());
                if (borrowed) {
                    auto value = borrowed.Value().Get();
                    ok = value && value.Value()->defaultsOk && edit(*value.Value());
                }
            }

            ok = ok && use(objects, created.Value().Handle());
            created.Value().Reset();
        }
    }

    return objects.Shutdown(objects.OwnerAccess()) && ok;
}

// edit로 만든 Board를 저장한 그래프다.
template <class Edit>
Result<Array<uint8>> SaveBoard(Allocator& allocator, BoardFixture& fixture, Edit&& edit,
                               const ObjectGraphSaveOptions& options = {}) noexcept {
    Result<Array<uint8>> graph = Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
    const bool ok =
        WithBoard(allocator, fixture, edit, [&](ObjectRegistry& objects, ObjectHandle handle) {
            graph = SaveObjectGraph(allocator, objects, objects.OwnerAccess(), handle, options);
            return true;
        });
    if (!ok && graph) {
        return Result<Array<uint8>>::Failure(ErrorCode::DependencyFailed);
    }

    return graph;
}

// 저장된 필드 하나의 tag와 값이다. 없으면 tag가 0이다. 값은 record를 빌린다.
struct StoredField {
    uint32 wire = 0;
    Span<const uint8> payload;

    bool Is(WireType type) const noexcept {
        return wire == static_cast<uint32>(type);
    }
};

inline StoredField FieldOfRecord(Allocator& allocator, Span<const uint8> record, Guid type,
                                 Guid field) noexcept {
    auto reader = RecordReader::Open(allocator, record, type, 1, 1, {OpenLimits(), 64});
    if (!reader) {
        return {};
    }

    auto found = reader.Value().Find(field);
    return found ? StoredField{found.Value().wireType, found.Value().payload} : StoredField{};
}

inline StoredField FieldOf(Allocator& allocator, Span<const uint8> graph, Guid field) noexcept {
    return FieldOfRecord(allocator, test::graph::NodeRecordAt(graph, 0), BoardId, field);
}

inline uint32 VersionOf(Span<const uint8> graph) noexcept {
    return test::graph::ReadU32(graph, test::graph::VersionOffset);
}

inline Tile MakeTile(uint32 index) noexcept {
    const double value = static_cast<double>(index);
    return Tile{Cell{value + 0.5, value + 0.25, -value}, value * 3.0};
}

template <class Tiles>
bool AddTiles(Tiles& tiles, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (!tiles.TryPushBack(MakeTile(index))) {
            return false;
        }
    }

    return true;
}

} // namespace packed_encode_fixture
