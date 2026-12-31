#include "StaticMeshCookCards.h"

#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMeshCardsValidation.h>
#include <Mesh/StaticMesh/StaticMeshLodGeometry.h>
#include <MeshRepresentation/MeshCardBuild.h>
#include <MeshTools/StaticMeshCook.h>
#include <Platform/Memory.h>

#include "MeshCookCommon.h"

// 정적 메시 쿠킹의 카드 단계다(StaticMeshCookCards.h).
namespace rocks::mesh_cook {
namespace {

// 너겟 값의 형식 버전이다(배치가 바뀌면 올린다).
constexpr uint32 CardsValueVersion = 1;

Result<ContentHash> CardsKey(const CookContext& context, const DistanceFieldCookInput& input,
                             const Box<double>& bounds, Span<const RepresentationSection> sections,
                             uint32 maxCards) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, StaticMeshCardsNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteU32(MeshCardBuildVersion);
    WriteRepresentationGeometryKey(writer, input);
    const double box[] = {bounds.min.x, bounds.min.y, bounds.min.z,
                          bounds.max.x, bounds.max.y, bounds.max.z};
    for (const double component : box) {
        writer.WriteF64(component);
    }

    writer.WriteList(sections.Size());
    for (const RepresentationSection& section : sections) {
        writer.WriteBool(section.inCards);
        writer.WriteBool(section.twoSided);
    }

    writer.WriteBool(input.build->generateDistanceFieldAsIfTwoSided);
    writer.WriteU32(maxCards);
    return writer.Finish();
}

void PutCardVector(ByteWriter& writer, const Vec3& value) noexcept {
    writer.WriteF32LE(value.x);
    writer.WriteF32LE(value.y);
    writer.WriteF32LE(value.z);
}

Vec3 ReadCardVector(ByteReader& reader) noexcept {
    const float x = reader.ReadF32LE();
    const float y = reader.ReadF32LE();
    const float z = reader.ReadF32LE();
    return Vec3(x, y, z);
}

// 값: 버전, 거의 양면인지, 상자 6 double, 카드 수, 카드마다 가운데·반 크기·방향이다.
Result<void> WriteCardsValue(const StaticMeshCards& cards, Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    writer.WriteU32LE(CardsValueVersion);
    writer.WriteU8(cards.mostlyTwoSided ? 1 : 0);
    const double box[] = {cards.bounds.min.x, cards.bounds.min.y, cards.bounds.min.z,
                          cards.bounds.max.x, cards.bounds.max.y, cards.bounds.max.z};
    for (const double component : box) {
        PutF64(writer, component);
    }

    writer.WriteU32LE(static_cast<uint32>(cards.cards.Size()));
    for (const StaticMeshCard& card : cards.cards) {
        PutCardVector(writer, card.center);
        PutCardVector(writer, card.halfExtent);
        writer.WriteU32LE(card.direction);
    }

    return writer.Status();
}

// 적중 값을 받아들일 수 있으면 cards에 채운다(아니면 거짓). 오류는 할당 실패뿐이다.
Result<bool> AcceptCards(const NuggetCacheGetResult& got, StaticMeshCards& cards) noexcept {
    if (got.values.Size() != 1 || got.values[0].id != NuggetSccValueId(0, 0)) {
        return Result<bool>::Success(false);
    }

    ByteReader reader(got.values[0].bytes.View());
    const uint32 version = reader.ReadU32LE();
    const uint8 twoSided = reader.ReadU8();
    double box[6] = {};
    for (double& component : box) {
        component = reader.ReadF64LE();
    }

    const uint32 count = reader.ReadU32LE();
    if (reader.Failed() || version != CardsValueVersion || twoSided > 1 ||
        count > StaticMeshMaxCards) {
        return Result<bool>::Success(false);
    }

    cards.mostlyTwoSided = twoSided != 0;
    cards.bounds = Box<double>(Vec3d(box[0], box[1], box[2]), Vec3d(box[3], box[4], box[5]));
    if (auto reserved = cards.cards.TryReserve(count); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < count; ++index) {
        StaticMeshCard card;
        card.center = ReadCardVector(reader);
        card.halfExtent = ReadCardVector(reader);
        card.direction = reader.ReadU32LE();
        (void)cards.cards.TryPushBack(card);
    }

    return Result<bool>::Success(!reader.Failed() && reader.Remaining() == 0 &&
                                 ValidateStaticMeshCards(cards).IsOk());
}

Result<void> BuildCards(const CookContext& context, const DistanceFieldCookInput& input,
                        const Box<double>& bounds, Span<const RepresentationSection> values,
                        uint32 maxCards, StaticMeshCards& out) noexcept {
    Allocator& allocator = *context.allocator;
    Array<Vec3> positions(allocator);
    Array<uint32> indices(allocator);
    if (auto read = ReadStaticMeshLodGeometry(*input.lod, input.lodBytes, positions, indices);
        !read) {
        return CookFail(context, AssetDiagnosticCode::None, read.Error());
    }

    Array<MeshDistanceFieldSection> sections(allocator);
    if (auto reserved = sections.TryReserve(values.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index = 0; index < values.Size(); ++index) {
        MeshDistanceFieldSection section;
        section.firstIndex = input.lod->sections[index].firstIndex;
        section.triangleCount = input.lod->sections[index].triangleCount;
        section.included = values[index].inCards;
        section.twoSided = values[index].twoSided;
        (void)sections.TryPushBack(section);
    }

    MeshCardInput build;
    build.positions = positions.View();
    build.indices = indices.View();
    build.sections = sections.View();
    build.bounds = bounds;
    build.asIfTwoSided = input.build->generateDistanceFieldAsIfTwoSided;
    build.maxCards = maxCards;
    // worker와 나눠도 결과는 같다(키에 넣지 않는다).
    if (context.scheduler != nullptr && context.scratch != nullptr) {
        build.scheduler = context.scheduler;
        build.scratch = context.scratch;
    }

    if (auto built = BuildMeshCards(build, out); !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    return Result<void>::Success();
}

bool SameCardsValue(const NuggetCacheGetResult& got, Span<const uint8> value) noexcept {
    const Span<const uint8> stored = got.values[0].bytes.View();
    return stored.Size() == value.Size() &&
           platform::MemoryEquals(stored.Data(), value.Data(), value.Size());
}

} // namespace

Result<void> CookStaticMeshCards(CookContext& context, const DistanceFieldCookInput& input,
                                 const MeshDistanceFieldResult& field,
                                 Span<const RepresentationSection> sections, StaticMeshCards& out,
                                 uint64& builds) noexcept {
    Allocator& allocator = *context.allocator;
    out.Reset();
    const auto maxCards = static_cast<uint32>(math::Clamp(input.build->maxRadiaMeshCards, int32{0},
                                                          static_cast<int32>(StaticMeshMaxCards)));
    if (!field.IsPresent() || maxCards == 0) {
        return Result<void>::Success();
    }

    ContentHash key{};
    NuggetCacheGetResult got(allocator);
    bool hit = false;
    if (context.nuggets != nullptr) {
        auto localKey = CardsKey(context, input, field.bounds, sections, maxCards);
        if (!localKey) {
            return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
        }

        if (auto found = FindNugget(context, NuggetBucketMeshCards, localKey.Value(), key, got);
            !found) {
            return found;
        }

        if (got.status == NuggetStatus::Hit) {
            auto accepted = AcceptCards(got, out);
            if (!accepted) {
                return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
            }

            hit = accepted.Value();
            if (!hit) {
                if (auto rejected = RejectNugget(context, NuggetBucketMeshCards, key, got);
                    !rejected) {
                    return rejected;
                }
            }
        }
    }

    if (hit && !context.verifyNuggets) {
        return Result<void>::Success();
    }

    StaticMeshCards built(allocator);
    ++builds;
    if (auto made = BuildCards(context, input, field.bounds, sections, maxCards, built); !made) {
        return made;
    }

    NuggetValue value(allocator);
    value.id = NuggetSccValueId(0, 0);
    if (auto written = WriteCardsValue(built, value.bytes); !written) {
        return CookFail(context, AssetDiagnosticCode::None, written.Error());
    }

    if (hit && !SameCardsValue(got, value.bytes.View())) {
        return CookFail(context, AssetDiagnosticCode::NuggetMismatch, ErrorCode::InvalidArgument);
    }

    out = Move(built);
    if (context.nuggets == nullptr || hit) {
        return Result<void>::Success();
    }

    return PutNuggets(context, key, context.entry->id, Span<NuggetValue>(&value, 1),
                      NuggetBucketMeshCards);
}

} // namespace rocks::mesh_cook
