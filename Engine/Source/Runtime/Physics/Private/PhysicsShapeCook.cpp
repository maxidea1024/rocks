// 쿠킹 형상: hull·삼각형 메시 안쪽 형상 만들기·직렬화·복원(Docs/Design/PhysicsModule 7.1.30절
// PH6e3a, 계획 16.4절 cook — PC05).
#include <Physics/PhysicsShapeCook.h>

#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltRuntime.h"
#include "PhysicsLog.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// clang-format off
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Core/StreamOut.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
// clang-format on

namespace rocks {

namespace {

// 쿠킹 byte에 쓰는 Jolt 출력이다(Array<uint8>에 덧붙인다 — 할당 실패면 IsFailed).
class CookedShapeStreamOut final : public JPH::StreamOut {
public:
    explicit CookedShapeStreamOut(Array<uint8>& out) noexcept : out_(out) {
    }

    void WriteBytes(const void* data, size_t bytes) override {
        if (failed_) {
            return;
        }

        const usize start = out_.Size();
        if (!out_.TryResize(start + bytes)) {
            failed_ = true;
            return;
        }

        platform::MemoryCopy(out_.Data() + start, data, bytes);
    }

    bool IsFailed() const override {
        return failed_;
    }

private:
    Array<uint8>& out_;
    bool failed_ = false;
};

// 쿠킹 byte를 읽는 Jolt 입력이다. IsEOF는 끝을 넘어 읽으려 했는지다(Jolt는 복원 뒤 IsEOF를 실패로
// 본다 — 표준 입력 stream의 eof와 같은 뜻). 남은 byte는 Consumed로 따로 본다.
class CookedShapeStreamIn final : public JPH::StreamIn {
public:
    explicit CookedShapeStreamIn(Span<const uint8> bytes) noexcept : bytes_(bytes) {
    }

    void ReadBytes(void* data, size_t bytes) override {
        if (eof_ || bytes > bytes_.Size() - offset_) {
            eof_ = true;
            platform::MemoryZero(data, bytes);
            return;
        }

        platform::MemoryCopy(data, bytes_.Data() + offset_, bytes);
        offset_ += bytes;
    }

    bool IsEOF() const override {
        return eof_;
    }

    bool IsFailed() const override {
        return eof_;
    }

    bool Consumed() const noexcept {
        return !eof_ && offset_ == bytes_.Size();
    }

private:
    Span<const uint8> bytes_;
    usize offset_ = 0;
    bool eof_ = false;
};

// 형상을 out.bytes에 직렬화한다(out을 비우고 채운다). 오류: 할당 실패.
Result<void> SaveCookedShape(const JPH::Shape& shape, CookedShape& out) noexcept {
    out.bytes.Clear();
    CookedShapeStreamOut stream(out.bytes);
    shape.SaveBinaryState(stream);
    if (stream.IsFailed()) {
        out.bytes.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.hash = ContentHasher::Hash(out.bytes.View());
    return Result<void>::Success();
}

bool SameBits(float left, float right) noexcept {
    return platform::BitCast<uint32>(left) == platform::BitCast<uint32>(right);
}

} // namespace

CookedShapeFormat CurrentCookedShapeFormat(float collisionMarginFraction,
                                           float collisionMarginMax) noexcept {
    CookedShapeFormat format;
    format.libraryVersion = static_cast<uint64>(JPH_VERSION_ID);
    format.libraryCommit = PhysicsLibraryCommit;
    format.libraryPatch = PhysicsLibraryPatch;
    format.schema = PhysicsCookSchema;
    format.axisMapping = PhysicsCookAxisMapping;
    format.unitConversion = PhysicsCookUnitConversion;
    format.collisionMarginFraction = collisionMarginFraction;
    format.collisionMarginMax = collisionMarginMax;
    return format;
}

const char* CookedShapeFormatMismatch(const CookedShapeFormat& cooked,
                                      const CookedShapeFormat& current,
                                      bool compareMargin) noexcept {
    if (cooked.libraryVersion != current.libraryVersion) {
        return "libraryVersion";
    }

    if (cooked.libraryCommit != current.libraryCommit) {
        return "libraryCommit";
    }

    if (cooked.libraryPatch != current.libraryPatch) {
        return "libraryPatch";
    }

    if (cooked.schema != current.schema) {
        return "schema";
    }

    if (cooked.axisMapping != current.axisMapping) {
        return "axisMapping";
    }

    if (cooked.unitConversion != current.unitConversion) {
        return "unitConversion";
    }

    if (compareMargin &&
        !SameBits(cooked.collisionMarginFraction, current.collisionMarginFraction)) {
        return "collisionMarginFraction";
    }

    if (compareMargin && !SameBits(cooked.collisionMarginMax, current.collisionMarginMax)) {
        return "collisionMarginMax";
    }

    return nullptr;
}

Result<void> CookConvexShape(Span<const Vec3d> points, const PhysicsSettings& settings,
                             CookedShape& out) noexcept {
    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    // scale 1의 UE margin이다(실행 중 hull과 같은 식 — net 1).
    physics::BodyShapeOptions options;
    options.collisionMarginFraction = static_cast<double>(settings.collisionMarginFraction);
    options.collisionMarginMax = static_cast<double>(settings.collisionMarginMax);
    auto input =
        physics::PrepareHull(points, Vec3d::Zero(), Quatd::Identity(), Vec3d::One(), options);
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    auto created = physics::CreateHull(input.Value(), points.Size());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    out.format =
        CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
    return SaveCookedShape(*created.Value(), out);
}

Result<void> CookTriangleMeshShape(Span<const Vec3d> vertices, Span<const uint32> indices,
                                   const PhysicsSettings& settings, CookedShape& out) noexcept {
    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    auto created = physics::CreateTriangleMesh(vertices, indices, Vec3d::Zero(), Quatd::Identity());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    out.format =
        CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
    return SaveCookedShape(*created.Value(), out);
}

namespace physics {

void WarnConvexRejected(const char* reason, usize points) noexcept {
    Log::Warning(LogPhysics, "Convex collision element with {Points} points was rejected: {Reason}",
                 static_cast<uint64>(points), reason);
}

void WarnTriangleMeshRejected(const char* reason, usize vertices) noexcept {
    Log::Warning(LogPhysics,
                 "Triangle mesh collision element with {Vertices} vertices was rejected: {Reason}",
                 static_cast<uint64>(vertices), reason);
}

Result<HullInput> PrepareHull(Span<const Vec3d> points, const Vec3d& center, const Quatd& rotation,
                              const Vec3d& net, const BodyShapeOptions& options) noexcept {
    const usize count = points.Size();
    auto reject = [&](const char* reason) noexcept {
        WarnConvexRejected(reason, count);
        return Result<HullInput>::Failure(ErrorCode::InvalidArgument);
    };

    if (count < ConvexHullMinPoints) {
        return reject("too few points");
    }

    auto unit = rotation.TryNormalize();
    if (!unit) {
        return reject("invalid rotation");
    }

    HullInput input;
    input.points.reserve(count);
    Vec3d low = Vec3d::Zero();
    Vec3d high = Vec3d::Zero();
    bool first = true;
    for (const Vec3d& point : points) {
        if (!math::IsFinite(point.x) || !math::IsFinite(point.y) || !math::IsFinite(point.z)) {
            return reject("non-finite point");
        }

        const Vec3d body = center + unit.Value().RotateVector(point);
        low = first ? body
                    : Vec3d(math::Min(low.x, body.x), math::Min(low.y, body.y),
                            math::Min(low.z, body.z));
        high = first ? body
                     : Vec3d(math::Max(high.x, body.x), math::Max(high.y, body.y),
                             math::Max(high.z, body.z));
        first = false;
        input.points.push_back(ToJoltDisplacement(body));
    }

    const Vec3d size = high - low;
    const Vec3d magnitude(math::Abs(net.x), math::Abs(net.y), math::Abs(net.z));
    const double scaledMin =
        math::Min(size.x * magnitude.x, math::Min(size.y * magnitude.y, size.z * magnitude.z));
    const double margin =
        math::Min(scaledMin * options.collisionMarginFraction, options.collisionMarginMax);
    const double minScale = math::Min(magnitude.x, math::Min(magnitude.y, magnitude.z));
    input.convexRadius = ToJoltLength(margin / minScale);
    return Result<HullInput>::Success(Move(input));
}

Result<JPH::Ref<JPH::Shape>> CreateHull(const HullInput& input, usize count) noexcept {
    const JPH::ConvexHullShapeSettings settings(input.points, input.convexRadius);
    JPH::Shape::ShapeResult created = settings.Create();
    if (created.HasError()) {
        WarnConvexRejected(created.GetError().c_str(), count);
        return Result<JPH::Ref<JPH::Shape>>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<JPH::Ref<JPH::Shape>>::Success(created.Get());
}

Result<JPH::Ref<JPH::Shape>> CreateTriangleMesh(Span<const Vec3d> vertexValues,
                                                Span<const uint32> indices, const Vec3d& center,
                                                const Quatd& rotation) noexcept {
    using MeshResult = Result<JPH::Ref<JPH::Shape>>;
    const usize vertexCount = vertexValues.Size();
    auto reject = [&](const char* reason) noexcept {
        WarnTriangleMeshRejected(reason, vertexCount);
        return MeshResult::Failure(ErrorCode::InvalidArgument);
    };

    if (vertexCount < TriangleMeshMinVertices) {
        return reject("too few vertices");
    }

    if (indices.IsEmpty() || indices.Size() % TriangleMeshIndicesPerTriangle != 0) {
        return reject("index count is not a positive multiple of three");
    }

    auto unit = rotation.TryNormalize();
    if (!unit) {
        return reject("invalid rotation");
    }

    JPH::VertexList vertices;
    vertices.reserve(vertexCount);
    for (const Vec3d& point : vertexValues) {
        if (!math::IsFinite(point.x) || !math::IsFinite(point.y) || !math::IsFinite(point.z)) {
            return reject("non-finite vertex");
        }

        const JPH::Vec3 body = ToJoltDisplacement(center + unit.Value().RotateVector(point));
        vertices.push_back(JPH::Float3(body.GetX(), body.GetY(), body.GetZ()));
    }

    JPH::IndexedTriangleList triangles;
    triangles.reserve(indices.Size() / TriangleMeshIndicesPerTriangle);
    for (usize first = 0; first < indices.Size(); first += TriangleMeshIndicesPerTriangle) {
        const uint32 a = indices[first];
        const uint32 b = indices[first + 1];
        const uint32 c = indices[first + 2];
        if (a >= vertexCount || b >= vertexCount || c >= vertexCount) {
            return reject("index out of range");
        }

        triangles.push_back(JPH::IndexedTriangle(a, b, c));
    }

    const usize given = triangles.size();
    const JPH::MeshShapeSettings settings(Move(vertices), Move(triangles));
    // Jolt가 퇴화·중복 삼각형을 버린다(MeshShapeSettings::Sanitize) — 조용히 넘기지 않는다.
    if (settings.mIndexedTriangles.size() != given) {
        Log::Warning(LogPhysics,
                     "Triangle mesh collision element dropped {Dropped} degenerate or duplicate "
                     "triangles of {Triangles}",
                     static_cast<uint64>(given - settings.mIndexedTriangles.size()),
                     static_cast<uint64>(given));
    }

    JPH::Shape::ShapeResult created = settings.Create();
    if (created.HasError()) {
        return reject(created.GetError().c_str());
    }

    return MeshResult::Success(created.Get());
}

Result<JPH::Ref<JPH::Shape>> RestoreCookedShape(const CookedShape& cooked,
                                                JPH::EShapeSubType expected) noexcept {
    using RestoreResult = Result<JPH::Ref<JPH::Shape>>;
    // 해시가 맞아야 해석한다(Jolt 복원은 배열 길이 칸으로 먼저 할당하고 내부 index를 검사하지
    // 않는다 — 손상 byte가 거대 할당 Fatal이나 질의 중 범위 밖 읽기가 되지 않게).
    if (ContentHasher::Hash(cooked.bytes.View()) != cooked.hash) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    // 첫 byte가 형상 종류다(Shape::SaveBinaryState). 모르는 종류 번호로 Jolt factory 표를 넘어
    // 읽지 않게 복원 전에 확인한다.
    static_assert(sizeof(JPH::EShapeSubType) == 1, "cooked shapes start with a one-byte subtype");
    if (cooked.bytes.IsEmpty() ||
        cooked.bytes[0] != static_cast<uint8>(static_cast<JPH::uint8>(expected))) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    CookedShapeStreamIn stream(cooked.bytes.View());
    JPH::Shape::ShapeResult restored = JPH::Shape::sRestoreFromBinaryState(stream);
    if (restored.HasError() || !stream.Consumed() || restored.Get()->GetSubType() != expected) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    return RestoreResult::Success(restored.Get());
}

} // namespace physics

} // namespace rocks
