#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PackedArrayEncodeTestSupport.h"

// Packed를 지정한 배열을 그래프에 묶음으로 쓰는
// 시험이다(Docs/Design/PackedStructArray.ko.md 4.1절).
using namespace rocks;

namespace packed_array_encode_tests_file {

using namespace packed_encode_fixture;

namespace {

ObjectGraphSaveOptions TaggedOptions() noexcept {
    ObjectGraphSaveOptions options;
    options.packStructArrays = false;
    return options;
}

// Tile 구성의 머리를 형식 설명(3.1절)대로 직접 쓴다.
bool WriteTileHeader(ArchiveWriter& out, uint32 count) noexcept {
    const uint32 number = static_cast<uint32>(WireType::F64);
    const uint32 record = static_cast<uint32>(WireType::Record);
    return out.WriteU8(1) && out.WriteU32(count) && out.WriteU32(5) && out.WriteGuid(TileId) &&
           out.WriteU32(1) && out.WriteU32(2) && out.WriteGuid(AtId) && out.WriteU32(record) &&
           out.WriteGuid(CellId) && out.WriteU32(1) && out.WriteU32(3) && out.WriteGuid(CellXId) &&
           out.WriteU32(number) && out.WriteGuid(CellYId) && out.WriteU32(number) &&
           out.WriteGuid(CellZId) && out.WriteU32(number) && out.WriteGuid(AngleId) &&
           out.WriteU32(number);
}

// Mark의 값 하나를 구성 순서로 쓴다.
bool WriteMarkRow(ArchiveWriter& out, const Mark& mark) noexcept {
    return out.WriteF32(mark.x) && out.WriteBool(mark.on) && out.WriteU32(mark.small) &&
           out.WriteI64(mark.wide) && out.WriteU32(mark.tint) &&
           out.WriteI64(static_cast<int64>(mark.group)) && out.WriteF32(mark.plate.width) &&
           out.WriteF32(mark.plate.height) && out.WriteU64(mark.mask);
}

Mark MakeMark(uint32 index) noexcept {
    Mark mark;
    mark.x = static_cast<float>(index) + 0.5f;
    mark.on = index % 2 == 0;
    mark.small = static_cast<uint8>(250 + index);
    mark.wide = -100000 - static_cast<int32>(index);
    mark.tint = 0xff000000u + index;
    mark.group = index % 2 == 0 ? TextureGroup::World : TextureGroup::EightBitData;
    mark.plate = Plate{static_cast<float>(index), 7.0f};
    mark.mask = uint64{index} << 50;
    return mark;
}

} // namespace

// 머리와 값의 byte가 형식 설명과 정확히 같고, 묶음이 든 그래프만 버전 4다.
TEST(PackedArrayEncode_WritesTheDocumentedBytes) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto graph =
            SaveBoard(allocator, fixture, [](Board& board) { return AddTiles(board.tiles, 3); });
        REQUIRE(graph);
        CHECK(VersionOf(graph.Value().View()) == PackedObjectGraphFormatVersion);
        const StoredField tiles = FieldOf(allocator, graph.Value().View(), TilesId);
        REQUIRE(tiles.Is(WireType::PackedRecords));
        ArchiveWriter golden(allocator, OpenLimits());
        REQUIRE(WriteTileHeader(golden, 3));
        for (uint32 index = 0; index < 3; ++index) {
            const Tile tile = MakeTile(index);
            REQUIRE(golden.WriteF64(tile.at.x) && golden.WriteF64(tile.at.y) &&
                    golden.WriteF64(tile.at.z) && golden.WriteF64(tile.angle));
        }

        CHECK(test::graph::SameBytes(tiles.payload, golden.View()));
    }

    CHECK(fixture.Close());
}

// 저장된 byte의 형식 버전은 머리만 보고 읽는다. 묶기를 끄고 저장하면 3이고, 잘린 머리와 다른
// magic은 손상, 모르는 버전은 미지원이다.
TEST(PackedArrayEncode_ReadsTheFormatVersionFromTheHeader) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto graph =
            SaveBoard(allocator, fixture, [](Board& board) { return AddTiles(board.tiles, 2); });
        REQUIRE(graph);
        auto packed = ReadGraphFormatVersion(graph.Value().View());
        REQUIRE(packed);
        CHECK(packed.Value() == PackedObjectGraphFormatVersion);
        constexpr usize HeadBytes = 12;
        CHECK(ReadGraphFormatVersion(graph.Value().View().Slice(0, HeadBytes)));
        CHECK(ReadGraphFormatVersion(graph.Value().View().Slice(0, HeadBytes - 1)).Error() ==
              ErrorCode::CorruptData);
        CHECK(ReadGraphFormatVersion({}).Error() == ErrorCode::CorruptData);
        constexpr usize VersionAt = 8;
        graph.Value()[VersionAt] = static_cast<uint8>(PackedObjectGraphFormatVersion + 1);
        CHECK(ReadGraphFormatVersion(graph.Value().View()).Error() == ErrorCode::Unsupported);
        graph.Value()[VersionAt] = static_cast<uint8>(ObjectGraphFormatVersion);
        auto tagged = ReadGraphFormatVersion(graph.Value().View());
        REQUIRE(tagged);
        CHECK(tagged.Value() == ObjectGraphFormatVersion);
        graph.Value()[0] ^= 1;
        CHECK(ReadGraphFormatVersion(graph.Value().View()).Error() == ErrorCode::CorruptData);
    }

    CHECK(fixture.Close());
}

// 복사하는 잎과 멤버 함수로 쓰는 잎이 섞인 원소도 잎마다 쓴 byte와 같다.
TEST(PackedArrayEncode_MixesCopiedAndConvertedLeaves) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto graph = SaveBoard(allocator, fixture, [](Board& board) {
            bool ok = true;
            for (uint32 index = 0; index < 5; ++index) {
                ok = ok && board.marks.TryPushBack(MakeMark(index));
            }

            return ok;
        });
        REQUIRE(graph);
        const StoredField marks = FieldOf(allocator, graph.Value().View(), MarksId);
        REQUIRE(marks.Is(WireType::PackedRecords));
        ArchiveWriter rows(allocator, OpenLimits());
        for (uint32 index = 0; index < 5; ++index) {
            REQUIRE(WriteMarkRow(rows, MakeMark(index)));
        }

        // Bool 1 + F32·U32 네 개 + F32 하나 + I64·U64 세 개다.
        REQUIRE(rows.ByteCount() == 5 * (1 + 5 * 4 + 3 * 8));
        REQUIRE(marks.payload.Size() > rows.ByteCount());
        CHECK(test::graph::SameBytes(
            marks.payload.Slice(marks.payload.Size() - rows.ByteCount(), rows.ByteCount()),
            rows.View()));
    }

    CHECK(fixture.Close());
}

// 메모리 값이 0이나 1이 아닌 bool도 저장한 byte는 0이나 1이라 다시 열린다.
TEST(PackedArrayEncode_NormalizesBoolBytes) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto graph = SaveBoard(allocator, fixture, [](Board& board) {
            const uint8 raw = 0xff;
            if (!board.marks.TryPushBack(Mark{})) {
                return false;
            }

            platform::MemoryCopy(&board.marks[0].on, &raw, 1);
            return true;
        });
        REQUIRE(graph);
        CHECK(LoadAndSave(allocator, fixture.base, graph.Value().View()));
    }

    CHECK(fixture.Close());
}

// 지정하지 않은 배열, 빈 배열, 묶기를 끈 저장은 지금처럼 RecordList이고 그래프도 버전 3이다.
TEST(PackedArrayEncode_KeepsTheTaggedFormElsewhere) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto loose =
            SaveBoard(allocator, fixture, [](Board& board) { return AddTiles(board.loose, 3); });
        REQUIRE(loose);
        CHECK(VersionOf(loose.Value().View()) == ObjectGraphFormatVersion);
        const StoredField tagged = FieldOf(allocator, loose.Value().View(), LooseId);
        CHECK(tagged.Is(WireType::RecordList));
        const StoredField empty = FieldOf(allocator, loose.Value().View(), TilesId);
        CHECK(empty.Is(WireType::RecordList) && empty.payload.Size() == 4);

        auto off = SaveBoard(
            allocator, fixture, [](Board& board) { return AddTiles(board.tiles, 3); },
            TaggedOptions());
        REQUIRE(off);
        CHECK(VersionOf(off.Value().View()) == ObjectGraphFormatVersion);
        const StoredField tiles = FieldOf(allocator, off.Value().View(), TilesId);
        CHECK(tiles.Is(WireType::RecordList));
        CHECK(test::graph::SameBytes(tiles.payload, tagged.payload));
    }

    CHECK(fixture.Close());
}

// struct 안, Atomic struct 안, struct 원소 배열과 Map 안의 지정한 배열, NetArray와 NetList도 묶고,
// 읽어 다시 저장하면 같은 byte다. 태그형으로 저장한 옛 그래프도 같은 값으로 읽어 묶음으로 저장한다.
TEST(PackedArrayEncode_RoundTripsEveryPlacement) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto fill = [](Board& board) {
            bool ok = AddTiles(board.tiles, 40) && AddTiles(board.loose, 2) &&
                      AddTiles(board.layer.tiles, 3) && AddTiles(board.seal.tiles, 4) &&
                      board.marks.TryPushBack(MakeMark(1)) && board.marks.TryPushBack(MakeMark(2));
            for (uint32 index = 0; ok && index < 3; ++index) {
                ok = board.layers.TryEmplaceBack(board.layers.GetAllocator()) &&
                     AddTiles(board.layers[index].tiles, index);
            }

            Layer group(board.layers.GetAllocator());
            ok = ok && AddTiles(group.tiles, 2) && board.groups.Insert(1u, Move(group));
            return ok && AddTiles(board.shared, 5) && AddTiles(board.listed, 6);
        };
        auto packed = SaveBoard(allocator, fixture, fill);
        auto tagged = SaveBoard(allocator, fixture, fill, TaggedOptions());
        REQUIRE(packed && tagged);
        CHECK(VersionOf(packed.Value().View()) == PackedObjectGraphFormatVersion);
        CHECK(VersionOf(tagged.Value().View()) == ObjectGraphFormatVersion);
        const StoredField layer = FieldOf(allocator, packed.Value().View(), LayerFieldId);
        const StoredField seal = FieldOf(allocator, packed.Value().View(), SealFieldId);
        CHECK(FieldOfRecord(allocator, layer.payload, LayerId, LayerTilesId)
                  .Is(WireType::PackedRecords));
        CHECK(FieldOfRecord(allocator, seal.payload, SealId, SealTilesId)
                  .Is(WireType::PackedRecords));
        CHECK(FieldOf(allocator, packed.Value().View(), LayersId).Is(WireType::RecordList));
        for (Guid field : {SharedId, ListedId}) {
            CHECK(FieldOf(allocator, packed.Value().View(), field).Is(WireType::PackedRecords));
            CHECK(FieldOf(allocator, tagged.Value().View(), field).Is(WireType::RecordList));
        }

        auto again = LoadAndSave(allocator, fixture.base, packed.Value().View());
        auto upgraded = LoadAndSave(allocator, fixture.base, tagged.Value().View());
        CHECK(SameOutcome(again, packed));
        CHECK(SameOutcome(upgraded, packed));
    }

    CHECK(fixture.Close());
}

// 포함 필터가 원소의 안쪽 struct에서 뒤의 멤버만 빼도 RecordList다. Atomic struct 안에서는 멤버가
// 모두 남아 묶는다.
TEST(PackedArrayEncode_FallsBackWhenTheFilterDropsMembers) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        ObjectGraphSaveOptions options;
        options.policy.includeFlags = static_cast<uint32>(FieldFlags::SaveGame);
        auto tilesOnly = SaveBoard(
            allocator, fixture, [](Board& board) { return AddTiles(board.tiles, 2); }, options);
        auto both = SaveBoard(
            allocator, fixture,
            [](Board& board) { return AddTiles(board.tiles, 2) && AddTiles(board.seal.tiles, 2); },
            options);
        ObjectGraphSaveOptions tagged = options;
        tagged.packStructArrays = false;
        auto reference = SaveBoard(
            allocator, fixture, [](Board& board) { return AddTiles(board.tiles, 2); }, tagged);
        REQUIRE(tilesOnly && both && reference);
        CHECK(FieldOf(allocator, tilesOnly.Value().View(), TilesId).Is(WireType::RecordList));
        CHECK(SameOutcome(tilesOnly, reference));
        const StoredField seal = FieldOf(allocator, both.Value().View(), SealFieldId);
        CHECK(FieldOfRecord(allocator, seal.payload, SealId, SealTilesId)
                  .Is(WireType::PackedRecords));
        CHECK(VersionOf(both.Value().View()) == PackedObjectGraphFormatVersion);
    }

    CHECK(fixture.Close());
}

// 차이 저장은 태그형 기본값 레코드와 형식 차이를 풀어 견준다(Map 값 안의 배열도). 같은 값은
// 생략하고 그래프 버전에도 세지 않는다.
TEST(PackedArrayEncode_OmitsValuesEqualToTheClassDefaults) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator, 3);
    REQUIRE(fixture.ok);
    {
        ObjectGraphSaveOptions options;
        options.baseline = GraphBaseline::Editor;
        auto save = [&](auto&& edit) { return SaveBoard(allocator, fixture, edit, options); };
        auto same = save([](Board&) { return true; });
        REQUIRE(same);
        CHECK(VersionOf(same.Value().View()) == ObjectGraphFormatVersion);
        CHECK(FieldOf(allocator, same.Value().View(), TilesId).wire == 0);
        CHECK(FieldOf(allocator, same.Value().View(), LooseId).wire == 0);
        CHECK(FieldOf(allocator, same.Value().View(), LayerFieldId).wire == 0);
        CHECK(FieldOf(allocator, same.Value().View(), SealFieldId).wire == 0);
        CHECK(FieldOf(allocator, same.Value().View(), GroupsId).wire == 0);

        // 값 하나, 원소 수, Atomic struct 안의 값이 다르면 그 필드만 저장한다.
        auto one = save([](Board& board) {
            board.tiles[2].at.z = 100.0;
            return true;
        });
        REQUIRE(one);
        CHECK(VersionOf(one.Value().View()) == PackedObjectGraphFormatVersion);
        CHECK(FieldOf(allocator, one.Value().View(), TilesId).Is(WireType::PackedRecords));
        CHECK(FieldOf(allocator, one.Value().View(), LayerFieldId).wire == 0);
        auto longer = save(
            [](Board& board) { return static_cast<bool>(board.layer.tiles.TryPushBack(Tile{})); });
        REQUIRE(longer);
        const StoredField layer = FieldOf(allocator, longer.Value().View(), LayerFieldId);
        CHECK(layer.Is(WireType::Record));
        CHECK(FieldOfRecord(allocator, layer.payload, LayerId, LayerTilesId)
                  .Is(WireType::PackedRecords));
        CHECK(FieldOf(allocator, longer.Value().View(), TilesId).wire == 0);
        auto sealed = save([](Board& board) {
            board.seal.tiles[0].angle = -1.0;
            return true;
        });
        REQUIRE(sealed);
        CHECK(FieldOf(allocator, sealed.Value().View(), SealFieldId).Is(WireType::Record));
        CHECK(VersionOf(sealed.Value().View()) == PackedObjectGraphFormatVersion);

        auto grouped = save([](Board& board) {
            Layer* group = board.groups.Find(Board::DefaultGroup);
            if (group == nullptr) {
                return false;
            }

            group->tiles[0].at.y = 9.0;
            return true;
        });
        REQUIRE(grouped);
        CHECK(FieldOf(allocator, grouped.Value().View(), GroupsId).wire != 0);
        CHECK(FieldOf(allocator, grouped.Value().View(), SealFieldId).wire == 0);
        CHECK(VersionOf(grouped.Value().View()) == PackedObjectGraphFormatVersion);

        // 비운 배열은 기본값과 다르고 묶음이 없다.
        auto cleared = save([](Board& board) {
            board.tiles.Clear();
            return true;
        });
        REQUIRE(cleared);
        CHECK(FieldOf(allocator, cleared.Value().View(), TilesId).Is(WireType::RecordList));
        CHECK(VersionOf(cleared.Value().View()) == ObjectGraphFormatVersion);
        for (const Result<Array<uint8>>* graph : {&one, &longer, &sealed, &grouped, &cleared}) {
            auto loaded = LoadAndSave(allocator, fixture.base, graph->Value().View());
            CHECK(loaded);
        }
    }

    CHECK(fixture.Close());
}

// 형식 버전이 없는 자리(객체 Record, struct Record)는 묶지 않는다.
TEST(PackedArrayEncode_NeverPacksOutsideGraphs) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        const bool ok = WithBoard(
            allocator, fixture,
            [](Board& board) {
                return AddTiles(board.tiles, 2) && AddTiles(board.loose, 2) &&
                       AddTiles(board.layer.tiles, 2);
            },
            [&](ObjectRegistry& objects, ObjectHandle handle) {
                ObjectRecordReferences references;
                references.number = [](ObjectHandle, bool, void*) noexcept {
                    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
                };
                auto record = EncodeObjectRecord(allocator, objects, objects.OwnerAccess(), handle,
                                                 references, {});
                CHECK(record);
                if (!record) {
                    return false;
                }

                const StoredField tiles =
                    FieldOfRecord(allocator, record.Value().View(), BoardId, TilesId);
                const StoredField loose =
                    FieldOfRecord(allocator, record.Value().View(), BoardId, LooseId);
                CHECK(tiles.Is(WireType::RecordList));
                CHECK(test::graph::SameBytes(tiles.payload, loose.payload));

                Layer layer(allocator);
                auto lease = fixture.base.types.AcquireValueType(LayerId, TypeKind::Struct);
                const bool filled = AddTiles(layer.tiles, 2);
                CHECK(lease && filled);
                if (!lease || !filled) {
                    return false;
                }

                auto stored = SaveStructRecord(allocator, objects, objects.OwnerAccess(),
                                               lease.Value(), &layer);
                CHECK(stored &&
                      FieldOfRecord(allocator, stored.Value().View(), LayerId, LayerTilesId)
                          .Is(WireType::RecordList));
                return true;
            });
        CHECK(ok);
    }

    CHECK(fixture.Close());
}

// 필드 누계는 배열마다 구성 노드 수만큼만 는다. 필드의 MaxElements는 태그형과 같은 진단으로 막는다.
TEST(PackedArrayEncode_CountsTheLayoutOnce) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto fill = [](Board& board) { return AddTiles(board.tiles, 1000); };
        ObjectGraphSaveOptions options;
        // Board 필드 아홉, struct 필드의 멤버 둘, 구성 노드 다섯이다.
        options.limits.maxTotalFields = 9 + 2 + 5;
        CHECK(SaveBoard(allocator, fixture, fill, options));
        options.limits.maxTotalFields -= 1;
        auto fewer = SaveBoard(allocator, fixture, fill, options);
        CHECK(!fewer && fewer.Error() == ErrorCode::CapacityExceeded);
        options.limits.maxTotalFields += 1;
        options.limits.maxTotalElements = 999;
        auto elements = SaveBoard(allocator, fixture, fill, options);
        CHECK(!elements && elements.Error() == ErrorCode::CapacityExceeded);

        DiagnosticLog log;
        ObjectGraphSaveOptions logged;
        logged.hooks = &log;
        auto over = SaveBoard(
            allocator, fixture,
            [](Board& board) {
                bool ok = true;
                for (uint32 index = 0; index <= MarkLimit; ++index) {
                    ok = ok && board.marks.TryPushBack(Mark{});
                }

                return ok;
            },
            logged);
        CHECK(!over && over.Error() == ErrorCode::CapacityExceeded);
        CHECK(log.count == 1 && log.entries[0].kind == FieldDiagnosticKind::ArrayTooLong &&
              log.entries[0].field == MarksId && log.entries[0].value == MarkLimit + 1);
    }

    CHECK(fixture.Close());
}

// 선언되지 않은 enum 값이 든 원소는 태그형과 같은 오류로 저장을 막는다. 숫자 잎의 저장 오류는
// 태그형도 진단을 내지 않는다.
TEST(PackedArrayEncode_RejectsBadValuesLikeTheTaggedForm) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        auto fill = [](Board& board) {
            const bool ok = board.marks.TryPushBack(Mark{}) && board.marks.TryPushBack(Mark{});
            if (ok) {
                board.marks[1].group = static_cast<TextureGroup>(99);
            }

            return ok;
        };
        auto packed = SaveBoard(allocator, fixture, fill);
        auto tagged = SaveBoard(allocator, fixture, fill, TaggedOptions());
        CHECK(!packed && packed.Error() == ErrorCode::InvalidArgument);
        CHECK(!tagged && tagged.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.Close());
}

// 저장의 어느 할당이 실패해도 OutOfMemory이고 남는 메모리가 없다. 기준과 견주는 저장도 같다.
TEST(PackedArrayEncode_SurvivesEveryAllocationFailure) {
    SystemAllocator allocator;
    BoardFixture fixture(allocator, 2);
    REQUIRE(fixture.ok);
    {
        bool clean = true;
        const bool ok = WithBoard(
            allocator, fixture,
            [](Board& board) {
                return board.marks.TryPushBack(MakeMark(0)) &&
                       board.layer.tiles.TryPushBack(Tile{});
            },
            [&](ObjectRegistry& objects, ObjectHandle handle) {
                ObjectGraphSaveOptions options;
                options.baseline = GraphBaseline::Editor;
                test::NFailAllocator failure(allocator);
                auto save = [&]() noexcept {
                    return SaveObjectGraph(failure, objects, objects.OwnerAccess(), handle,
                                           options);
                };
                // 첫 저장이 클래스 기본값 레코드를 만들어 둔다.
                if (!save()) {
                    return false;
                }

                failure.DisableFailure();
                if (!save()) {
                    return false;
                }

                const uint64 attempts = failure.Attempts();
                const auto baseline = allocator.Stats().liveAllocations;
                clean = attempts != 0;
                for (uint64 index = 1; index <= attempts; ++index) {
                    failure.FailOnAttempt(index);
                    auto saved = save();
                    clean = clean && !saved && saved.Error() == ErrorCode::OutOfMemory &&
                            allocator.Stats().liveAllocations == baseline;
                }

                return true;
            });
        CHECK(ok);
        CHECK(clean);
    }

    CHECK(fixture.Close());
}

} // namespace packed_array_encode_tests_file
