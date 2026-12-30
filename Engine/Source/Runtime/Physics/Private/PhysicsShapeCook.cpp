// 쿠킹 형상: hull·삼각형 메시 안쪽 형상 만들기·직렬화·복원(Docs/Design/PhysicsModule 7.1.30절
// PH6e3a, 계획 16.4절 cook — PC05).
#include <Physics/PhysicsShapeCook.h>

#include "JoltBodyBuild.h"
#include "JoltConversions.h"
#include "JoltRuntime.h"
#include "PhysicsLog.h"

#include <ContentHashing/ContentHasher.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// clang-format off
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Core/StreamOut.h>
#include <Jolt/Core/UnorderedSet.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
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

    // hull은 슬롯 테이블을 싣지 않는다(메시를 구웠던 out을 다시 써도 복원이 CorruptData가 되지
    // 않게 비운다 — heightfield 쿠킹과 같은 계약).
    out.materialSlots.Clear();
    out.format =
        CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
    return SaveCookedShape(*created.Value(), out);
}

Result<void> CookTriangleMeshShape(Span<const Vec3d> vertices, Span<const uint32> indices,
                                   const PhysicsSettings& settings, CookedShape& out,
                                   Span<const uint16> slots) noexcept {
    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    // 쓰는 슬롯이 한도를 넘으면 쿠킹 형상 하나(메시)로 실을 수 없어(실행 중에는 나눈다) 슬롯 없이
    // 굽는다(7.1.32절 PH7b2b 한계 — 나눔 Warning 없이 이 Warning 하나).
    usize used = 0;
    if (!slots.IsEmpty()) {
        JPH::Array<uint8> seen(static_cast<usize>(NumericLimits<uint16>::Max()) + 1, 0);
        for (const uint16 slot : slots) {
            if (seen[slot] == 0) {
                seen[slot] = 1;
                ++used;
            }
        }
    }

    Span<const uint16> cookedSlots = slots;
    if (used > MaxCookedTriangleSlots) {
        Log::Warning(physics::LogPhysics,
                     "Cooked triangle mesh uses {Slots} material slots, more than {Limit}; it is "
                     "cooked without per-triangle material slots",
                     static_cast<uint64>(used), static_cast<uint64>(MaxCookedTriangleSlots));
        cookedSlots = Span<const uint16>();
    }

    auto created =
        physics::CreateTriangleMesh(vertices, indices, cookedSlots, Vec3d::Zero(),
                                    Quatd::Identity(), physics::TriangleMeshReport::Warn);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    out.materialSlots.Clear();
    const auto* mesh = static_cast<const JPH::MeshShape*>(created.Value().GetPtr());
    const JPH::PhysicsMaterialList& materials = mesh->GetMaterialList();
    if (auto reserved = out.materialSlots.TryReserve(materials.size()); !reserved) {
        return reserved;
    }

    for (const JPH::RefConst<JPH::PhysicsMaterial>& material : materials) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다. 우리 메시의 재질은 슬롯 재질뿐이다.
        (void)out.materialSlots.TryPushBack(
            static_cast<const physics::SlotPhysicsMaterial*>(material.GetPtr())->Slot());
    }

    out.format =
        CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
    return SaveCookedShape(*created.Value(), out);
}

Result<void> CookHeightfieldShape(const HeightfieldData& data, const PhysicsSettings& settings,
                                  CookedShape& out) noexcept {
    auto runtime = physics::JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<void>::Failure(runtime.Error());
    }

    if (const char* reason = physics::HeightfieldDataRejection(data)) {
        physics::WarnHeightfieldRejected(reason, data.sampleCount);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 쿠킹 형상은 원소 공간 원점이다(쿠킹 원소는 center 0 — 12.5절 PH13d).
    auto created = physics::CreateHeightfield(data, Vec3d::Zero());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    // 칸 번호가 곧 슬롯이라 슬롯 테이블을 싣지 않는다(복원이 256칸 테이블을 단다).
    out.materialSlots.Clear();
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
                                                Span<const uint32> indices,
                                                Span<const uint16> slots, const Vec3d& center,
                                                const Quatd& rotation,
                                                TriangleMeshReport report) noexcept {
    using MeshResult = Result<JPH::Ref<JPH::Shape>>;
    const usize vertexCount = vertexValues.Size();
    const bool warn = report == TriangleMeshReport::Warn;
    auto reject = [&](const char* reason) noexcept {
        if (warn) {
            WarnTriangleMeshRejected(reason, vertexCount);
        }

        return MeshResult::Failure(ErrorCode::InvalidArgument);
    };

    if (vertexCount < TriangleMeshMinVertices) {
        return reject("too few vertices");
    }

    if (indices.IsEmpty() || indices.Size() % TriangleMeshIndicesPerTriangle != 0) {
        return reject("index count is not a positive multiple of three");
    }

    const usize triangleCount = indices.Size() / TriangleMeshIndicesPerTriangle;
    if (!slots.IsEmpty() && slots.Size() != triangleCount) {
        return reject("material slot count differs from the triangle count");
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

    // 쓰는 슬롯을 처음 나온 순서로 압축 번호에 놓는다(7.1.32절 PH7b2 — Jolt 메시 재질 한도).
    // 조회표는 가장 큰 슬롯 번호까지다(deformable 원소는 자세마다 다시 만들므로 슬롯 번호 전체
    // 크기 테이블을 매번 잡지 않는다 — 9.9.1절 PH9e2b1).
    constexpr uint32 Unassigned = NumericLimits<uint32>::Max();
    JPH::Array<uint32> compactOf;
    JPH::Array<uint16> distinct;
    if (!slots.IsEmpty()) {
        uint16 largest = 0;
        for (const uint16 slot : slots) {
            largest = slot > largest ? slot : largest;
        }

        compactOf.resize(static_cast<usize>(largest) + 1, Unassigned);
        for (const uint16 slot : slots) {
            if (compactOf[slot] == Unassigned) {
                compactOf[slot] = static_cast<uint32>(distinct.size());
                distinct.push_back(slot);
            }
        }
    }

    // 압축 번호 MaxMeshShapeMaterials개마다 메시 하나다(하나면 그 메시, 여럿이면 StaticCompound).
    const usize groups =
        distinct.empty() ? 1
                         : (distinct.size() + MaxMeshShapeMaterials - 1) / MaxMeshShapeMaterials;
    JPH::Array<JPH::IndexedTriangleList> grouped(groups);
    // 삼각형마다 원래 번호를 싣는다(HitResult::faceIndex — 형상을 만들 때 순서가 바뀐다). 번호가
    // 다르면 Jolt가 중복 삼각형을 알아보지 못하므로 여기서 먼저 뺀다(처음 것을 남긴다).
    JPH::UnorderedSet<JPH::IndexedTriangle> seen;
    seen.reserve(static_cast<JPH::UnorderedSet<JPH::IndexedTriangle>::size_type>(triangleCount));
    usize duplicates = 0;
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const usize first = triangle * TriangleMeshIndicesPerTriangle;
        const uint32 a = indices[first];
        const uint32 b = indices[first + 1];
        const uint32 c = indices[first + 2];
        if (a >= vertexCount || b >= vertexCount || c >= vertexCount) {
            return reject("index out of range");
        }

        const uint32 material = slots.IsEmpty() ? 0 : compactOf[slots[triangle]];
        if (!seen.insert(JPH::IndexedTriangle(a, b, c, material).GetLowestIndexFirst()).second) {
            ++duplicates;
            continue;
        }

        grouped[material / MaxMeshShapeMaterials].push_back(JPH::IndexedTriangle(
            a, b, c, material % MaxMeshShapeMaterials, static_cast<uint32>(triangle)));
    }

    if (groups > 1 && warn) {
        // 메시를 나누면 나뉜 경계 모서리를 이웃 없는 모서리로 본다(Jolt active edge는 메시 하나
        // 안에서만 — 미끄러질 때 걸릴 수 있다, 7.1.32절 한계).
        Log::Warning(LogPhysics,
                     "Triangle mesh collision uses {Slots} material slots; it is split into "
                     "{Meshes} meshes and edges between them may catch sliding bodies",
                     static_cast<uint64>(distinct.size()), static_cast<uint64>(groups));
    }

    JPH::Array<JPH::Ref<JPH::MeshShapeSettings>> meshes;
    meshes.reserve(groups);
    usize given = duplicates;
    usize kept = 0;
    for (usize group = 0; group < groups; ++group) {
        JPH::PhysicsMaterialList materials;
        const usize firstMaterial = group * MaxMeshShapeMaterials;
        for (usize index = firstMaterial;
             index < distinct.size() && index < firstMaterial + MaxMeshShapeMaterials; ++index) {
            materials.push_back(new SlotPhysicsMaterial(distinct[index]));
        }

        given += grouped[group].size();
        JPH::Ref<JPH::MeshShapeSettings> settings =
            new JPH::MeshShapeSettings(vertices, Move(grouped[group]), Move(materials));
        settings->mPerTriangleUserData = true;
        kept += settings->mIndexedTriangles.size();
        // 모두 빠진 메시는 넣지 않는다(Jolt는 빈 메시를 거부한다 — 다른 메시는 쓸 수 있다).
        if (!settings->mIndexedTriangles.empty()) {
            meshes.push_back(settings);
        }
    }

    if (meshes.empty()) {
        return reject("every triangle is degenerate or duplicate");
    }

    // Jolt가 퇴화·중복 삼각형을 버린다(MeshShapeSettings::Sanitize) — 조용히 넘기지 않는다
    // (deformable 원소 다시 만들기는 그 자세의 퇴화라 남기지 않는다 — 9.9.1절 PH9e2b1).
    if (kept != given && warn) {
        Log::Warning(LogPhysics,
                     "Triangle mesh collision element dropped {Dropped} degenerate or duplicate "
                     "triangles of {Triangles}",
                     static_cast<uint64>(given - kept), static_cast<uint64>(given));
    }

    JPH::Shape::ShapeResult created;
    if (meshes.size() == 1) {
        created = meshes[0]->Create();
    } else {
        JPH::StaticCompoundShapeSettings compound;
        for (const JPH::Ref<JPH::MeshShapeSettings>& mesh : meshes) {
            compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), mesh);
        }

        created = compound.Create();
    }

    if (created.HasError()) {
        return reject(created.GetError().c_str());
    }

    return MeshResult::Success(created.Get());
}

int32 FaceIndexAt(const JPH::Shape& root, const JPH::SubShapeID& subShape) noexcept {
    JPH::SubShapeID remainder;
    const JPH::Shape* leaf = root.GetLeafShape(subShape, remainder);
    if (leaf == nullptr) {
        return NoHitFaceIndex;
    }

    if (leaf->GetSubType() == JPH::EShapeSubType::Mesh) {
        return static_cast<int32>(
            static_cast<const JPH::MeshShape*>(leaf)->GetTriangleUserData(remainder));
    }

    if (leaf->GetSubType() != JPH::EShapeSubType::HeightField) {
        return NoHitFaceIndex;
    }

    // Jolt는 표본 수를 블록 배수로 올리고 늘린 표본을 충돌 없음으로 둔다(12.3절). 칸 번호는 원래
    // 표본 수로 센다.
    const auto* field = static_cast<const JPH::HeightFieldShape*>(leaf);
    uint32 samples = field->GetSampleCount();
    while (samples > HeightfieldMinSampleCount && field->IsNoCollision(samples - 1, 0)) {
        --samples;
    }

    // Jolt 격자 x = Rocks Y, y = Rocks X다.
    JPH::uint row = 0;
    JPH::uint column = 0;
    JPH::uint triangle = 0;
    field->GetSubShapeCoordinates(remainder, row, column, triangle);
    return static_cast<int32>((row * (samples - 1) + column) * HeightfieldTrianglesPerCell +
                              triangle);
}

bool TriangleSlotAt(const JPH::Shape& root, const JPH::SubShapeID& subShape,
                    uint16& slot) noexcept {
    // Rocks 형상에서 기본이 아닌 Jolt 재질은 슬롯 재질뿐이다(볼록·기본 형상과 슬롯 없이 구운 복원
    // 메시는 기본 재질, 슬롯과 함께 구운 복원 메시는 RestoreCookedShape가 슬롯 재질을 단다
    // — 7.1.32절 PH7b2).
    const JPH::PhysicsMaterial* material = root.GetMaterial(subShape);
    if (material == nullptr || material == JPH::PhysicsMaterial::sDefault.GetPtr()) {
        return false;
    }

    slot = static_cast<const SlotPhysicsMaterial*>(material)->Slot();
    return true;
}

Result<JPH::Ref<JPH::Shape>> RestoreCookedShape(const CookedShape& cooked,
                                                JPH::EShapeSubType expected) noexcept {
    using RestoreResult = Result<JPH::Ref<JPH::Shape>>;
    // 해시가 맞아야 해석한다(Jolt 복원은 배열 길이 칸으로 먼저 할당하고 내부 index를 검사하지
    // 않는다 — 손상 byte가 거대 할당 Fatal이나 질의 중 범위 밖 읽기가 되지 않게).
    if (ContentHasher::Hash(cooked.bytes.View()) != cooked.hash) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    // 첫 byte가 형상 종류다(Shape::SaveBinaryState). 모르는 종류 번호로 Jolt factory 테이블을 넘어
    // 읽지 않게 복원 전에 확인한다.
    static_assert(sizeof(JPH::EShapeSubType) == 1, "cooked shapes start with a one-byte subtype");
    if (cooked.bytes.IsEmpty() ||
        cooked.bytes[0] != static_cast<uint8>(static_cast<JPH::uint8>(expected))) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    if (cooked.materialSlots.Size() > MaxMeshShapeMaterials ||
        (!cooked.materialSlots.IsEmpty() && expected != JPH::EShapeSubType::Mesh)) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    CookedShapeStreamIn stream(cooked.bytes.View());
    JPH::Shape::ShapeResult restored = JPH::Shape::sRestoreFromBinaryState(stream);
    if (restored.HasError() || !stream.Consumed() || restored.Get()->GetSubType() != expected) {
        return RestoreResult::Failure(ErrorCode::CorruptData);
    }

    // 삼각형 재질 index(5 bit)가 가리킬 수 있는 32칸을 모두 채운다(7.1.32절 PH7b2b — 직렬화는 재질
    // 수를 남기지 않는다). 쓰지 않는 칸은 기본 재질이라 부분 재질로 간다(범위 밖 읽기 없음).
    if (!cooked.materialSlots.IsEmpty()) {
        JPH::PhysicsMaterialRefC materials[MaxMeshShapeMaterials];
        for (usize index = 0; index < MaxMeshShapeMaterials; ++index) {
            materials[index] =
                index < cooked.materialSlots.Size()
                    ? JPH::PhysicsMaterialRefC(new SlotPhysicsMaterial(cooked.materialSlots[index]))
                    : JPH::PhysicsMaterial::sDefault;
        }

        restored.Get()->RestoreMaterialState(materials,
                                             static_cast<JPH::uint>(MaxMeshShapeMaterials));
    }

    // heightfield 칸 번호(8 bit)가 가리킬 256칸 슬롯 재질 테이블을 단다(12.5절 PH13d — 직렬화는
    // 재질 목록을 싣지 않는다).
    if (expected == JPH::EShapeSubType::HeightField) {
        JPH::PhysicsMaterialList materials;
        FillHeightfieldMaterials(materials);
        restored.Get()->RestoreMaterialState(materials.data(),
                                             static_cast<JPH::uint>(materials.size()));
    }

    return RestoreResult::Success(restored.Get());
}

} // namespace physics

} // namespace rocks
