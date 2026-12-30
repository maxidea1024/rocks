#include <WorldIntegration/Components/SplineMeshCookedCollision.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/ComponentValueChecks.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/CookedShapeBytes.h>

// 휘는 메시의 쿠킹한 충돌 byte다(Docs/Design/EngineRuntime 46.6절).
namespace rocks {

namespace {

constexpr usize SplineCookedMagicSize = 4;
constexpr uint8 SplineCookedMagic[SplineCookedMagicSize] = {'S', 'M', 'C', 'C'};
constexpr uint8 SplineCookedNoShape = 0;
constexpr uint8 SplineCookedHasShape = 1;
// 물리가 거부한 삼각형 형상이다(삼각형 자리에만 온다).
constexpr uint8 SplineCookedRefusedShape = 2;

void WriteSplineVector(ByteWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64LE(value.x);
    writer.WriteF64LE(value.y);
    writer.WriteF64LE(value.z);
}

// 멤버 초기화 차례로 읽으려고 성분마다 문장을 나눈다(함수 인자 평가 순서는 정해져 있지 않다).
Vec3d ReadSplineVector(ByteReader& reader) noexcept {
    Vec3d value;
    value.x = reader.ReadF64LE();
    value.y = reader.ReadF64LE();
    value.z = reader.ReadF64LE();
    return value;
}

bool IsRoundSplineKind(BodyGeometryKind kind) noexcept {
    return kind == BodyGeometryKind::Sphere || kind == BodyGeometryKind::Capsule ||
           kind == BodyGeometryKind::TaperedCapsule;
}

// 행이 담는 원소인지다. convex는 중심과 회전이 점에 이미 들어 있어 기본값이어야 한다.
bool IsSplineCookedElement(const BodyShapeElement& element) noexcept {
    const Quatd& rotation = element.rotation;
    if (!component_checks::FiniteVector(element.center) || !math::IsFinite(rotation.x) ||
        !math::IsFinite(rotation.y) || !math::IsFinite(rotation.z) || !math::IsFinite(rotation.w) ||
        !component_checks::NonNegative(element.radius) ||
        !component_checks::NonNegative(element.radius1) ||
        !component_checks::NonNegative(element.halfHeight)) {
        return false;
    }

    return IsRoundSplineKind(element.kind)
               ? !element.cooked
               : element.kind == BodyGeometryKind::Convex && element.center == Vec3d::Zero() &&
                     rotation == Quatd::Identity();
}

void WriteSplineElement(ByteWriter& writer, const BodyShapeElement& element) noexcept {
    writer.WriteU8(static_cast<uint8>(element.kind));
    writer.WriteU8(static_cast<uint8>(element.collisionEnabled));
    writer.WriteU8(element.contributeToMass ? 1 : 0);
    WriteSplineVector(writer, element.center);
    writer.WriteF64LE(element.rotation.x);
    writer.WriteF64LE(element.rotation.y);
    writer.WriteF64LE(element.rotation.z);
    writer.WriteF64LE(element.rotation.w);
    writer.WriteF64LE(element.radius);
    writer.WriteF64LE(element.radius1);
    writer.WriteF64LE(element.halfHeight);
}

bool IsAscending(Span<const uint32> numbers) noexcept {
    for (usize index = 1; index < numbers.Size(); ++index) {
        if (numbers[index] <= numbers[index - 1]) {
            return false;
        }
    }

    return true;
}

Result<void> WriteOptionalSplineShape(ByteWriter& writer,
                                      const SharedPtr<CookedShape>& shape) noexcept {
    writer.WriteU8(shape ? SplineCookedHasShape : SplineCookedNoShape);
    return shape ? WriteCookedShape(writer, *shape) : writer.Status();
}

// refused가 있으면 거부한 형상도 받아 참으로 둔다.
Result<void> ReadOptionalSplineShape(ByteReader& reader, Allocator& allocator,
                                     SharedPtr<CookedShape>& out, bool* refused) noexcept {
    const uint8 marker = reader.ReadU8();
    if (!reader.Failed() && marker == SplineCookedRefusedShape && refused != nullptr) {
        *refused = true;
        return Result<void>::Success();
    }

    if (reader.Failed() || marker > SplineCookedHasShape) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (marker == SplineCookedNoShape) {
        return Result<void>::Success();
    }

    auto shape = ReadCookedShape(reader, allocator);
    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    out = Move(shape.Value());
    return Result<void>::Success();
}

Result<void> ReadSplineElement(ByteReader& reader, Allocator& allocator,
                               BodyShapeElement& element) noexcept {
    const uint8 kind = reader.ReadU8();
    const uint8 enabled = reader.ReadU8();
    const uint8 mass = reader.ReadU8();
    element.center = ReadSplineVector(reader);
    element.rotation.x = reader.ReadF64LE();
    element.rotation.y = reader.ReadF64LE();
    element.rotation.z = reader.ReadF64LE();
    element.rotation.w = reader.ReadF64LE();
    element.radius = reader.ReadF64LE();
    element.radius1 = reader.ReadF64LE();
    element.halfHeight = reader.ReadF64LE();
    element.kind = static_cast<BodyGeometryKind>(kind);
    element.collisionEnabled = static_cast<CollisionEnabled>(enabled);
    element.contributeToMass = mass != 0;
    if (reader.Failed() || mass > 1 ||
        enabled > static_cast<uint8>(CollisionEnabled::QueryAndProbe) ||
        !IsSplineCookedElement(element)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return element.kind == BodyGeometryKind::Convex
               ? ReadOptionalSplineShape(reader, allocator, element.cooked, nullptr)
               : Result<void>::Success();
}

} // namespace

ContentHash SplineMeshCookedCollision::KeyOf(const SplineMeshCurve& curve,
                                             const AssetId& mesh) noexcept {
    ContentHasher hasher;
    curve.HashDeform(hasher);
    uint8 id[sizeof(Guid)];
    static_assert(sizeof(Guid) == 16);
    for (usize index = 0; index < 8; ++index) {
        id[index] = static_cast<uint8>(mesh.value.high >> (index * 8));
        id[index + 8] = static_cast<uint8>(mesh.value.low >> (index * 8));
    }

    hasher.Update(Span<const uint8>(id, sizeof(id)));
    return hasher.Finish();
}

Result<void> SplineMeshCookedCollision::TryWrite(Array<uint8>& out) const noexcept {
    if (elements.Size() > BodyGeometryMaxElements || (hasRefusedTriangles && triangles) ||
        (!mirroredTriangles.IsEmpty() && !triangles) || !IsAscending(mirroredTriangles.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const BodyShapeElement& element : elements) {
        if (!IsSplineCookedElement(element)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(SplineCookedMagic, SplineCookedMagicSize));
    writer.WriteU16LE(Version);
    writer.WriteU16LE(0);
    writer.WriteBytes(Span<const uint8>(key.bytes, ContentHash::Bytes));
    writer.WriteU32LE(skippedElements);
    writer.WriteU32LE(static_cast<uint32>(elements.Size()));
    for (const BodyShapeElement& element : elements) {
        WriteSplineElement(writer, element);
        if (element.kind != BodyGeometryKind::Convex) {
            continue;
        }

        if (auto written = WriteOptionalSplineShape(writer, element.cooked); !written) {
            return written;
        }
    }

    if (hasRefusedTriangles) {
        writer.WriteU8(SplineCookedRefusedShape);
        return writer.Status();
    }

    if (auto written = WriteOptionalSplineShape(writer, triangles); !written || !triangles) {
        return written;
    }

    writer.WriteU32LE(static_cast<uint32>(mirroredTriangles.Size()));
    for (const uint32 triangle : mirroredTriangles) {
        writer.WriteU32LE(triangle);
    }

    return writer.Status();
}

Result<SharedPtr<SplineMeshCookedCollision>>
SplineMeshCookedCollision::TryRead(Span<const uint8> bytes, Allocator& allocator) noexcept {
    using ReadResult = Result<SharedPtr<SplineMeshCookedCollision>>;
    ByteReader reader(bytes);
    for (const uint8 expected : SplineCookedMagic) {
        if (reader.ReadU8() != expected) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }
    }

    const uint16 version = reader.ReadU16LE();
    const uint16 reserved = reader.ReadU16LE();
    if (!reader.Failed() && version > Version) {
        return ReadResult::Failure(ErrorCode::Unsupported);
    }

    auto made = SharedPtr<SplineMeshCookedCollision>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    SplineMeshCookedCollision& cooked = *made.Value();
    (void)reader.ReadInto(Span<uint8>(cooked.key.bytes, ContentHash::Bytes));
    cooked.skippedElements = reader.ReadU32LE();
    const uint32 count = reader.ReadU32LE();
    if (reader.Failed() || version != Version || reserved != 0 || count > BodyGeometryMaxElements) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    for (uint32 index = 0; index < count; ++index) {
        BodyShapeElement element;
        if (auto read = ReadSplineElement(reader, allocator, element); !read) {
            return ReadResult::Failure(read.Error());
        }

        if (auto added = cooked.elements.TryPushBack(Move(element)); !added) {
            return ReadResult::Failure(added.Error());
        }
    }

    if (auto read = ReadOptionalSplineShape(reader, allocator, cooked.triangles,
                                            &cooked.hasRefusedTriangles);
        !read) {
        return ReadResult::Failure(read.Error());
    }

    if (cooked.triangles) {
        const uint32 mirrored = reader.ReadU32LE();
        if (reader.Failed() || reader.Remaining() / sizeof(uint32) < mirrored) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }

        if (auto reserved = cooked.mirroredTriangles.TryReserve(mirrored); !reserved) {
            return ReadResult::Failure(reserved.Error());
        }

        for (uint32 index = 0; index < mirrored; ++index) {
            // 용량을 앞에서 잡았으므로 실패하지 않는다.
            (void)cooked.mirroredTriangles.TryPushBack(reader.ReadU32LE());
        }

        if (!IsAscending(cooked.mirroredTriangles.View())) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }
    }

    if (!reader.AtEnd()) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    return made;
}

} // namespace rocks
