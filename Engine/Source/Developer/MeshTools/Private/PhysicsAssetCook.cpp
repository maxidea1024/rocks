#include <MeshTools/PhysicsAssetCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshTools/CookedShapeFormatKey.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsShapeCook.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetBody.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>
#include <Platform/Memory.h>

#include "CookPhysicsSettings.h"
#include "MeshCookCommon.h"

// physics asset 쿠킹 처리기다(Docs/Design/PhysicsModule 9.9.3절 PH9e4).
namespace rocks {

namespace {

constexpr LogCategory LogPhysicsAssetCook{"PhysicsAssetCook"};

// 너겟 머리 고정부(판·convex 수)와 convex마다 hull byte 수 칸의 byte다.
constexpr usize NuggetHeaderFixedBytes = 4 + 4;
constexpr usize NuggetHeaderConvexBytes = 8;

// 쿠킹할 convex 하나다(에디터 객체에서 짧은 Borrow로 복사한다).
struct PhysicsAssetConvexInput {
    CollisionConvex convex;
    usize body = 0;
    usize index = 0;
};

// 에디터 객체의 쿠킹 값을 비운다(쓰기 뒤 되돌리기 — 에디터 패키지의 쿠킹 값은 늘 비었다).
// 할당하지 않는다.
Result<void> RestorePhysicsAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle handle) noexcept {
    auto borrowed = registry.ResolveForWrite<PhysicsAsset>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PhysicsAsset& asset = *value.Value();
    asset.cookedFormat = CookedShapeFormat{};
    for (usize index = 0; index < asset.bodies.Size(); ++index) {
        asset.bodies[index].cookedConvexes.Clear();
    }

    return Result<void>::Success();
}

// 지역 키다(9.9.3절 PH9e4b — 머리, 타입, 쿠킹 형식 전체, convex마다 점·index bulk 정체성과
// transform bit). body 경계·다른 형상은 hull byte에 닿지 않아 넣지 않는다.
Result<ContentHash> PhysicsAssetLocalKey(const CookContext& context,
                                         Span<const PhysicsAssetConvexInput> inputs,
                                         const PhysicsSettings& physics) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, PhysicsAssetNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteGuid(TypeIdOf<PhysicsAsset>());
    WriteCookedShapeFormatKey(writer, physics);
    writer.WriteList(inputs.Size());
    for (const PhysicsAssetConvexInput& input : inputs) {
        const CollisionConvex& convex = input.convex;
        writer.WriteU64(convex.vertices.rawBytes);
        writer.WriteDigest(convex.vertices.hash);
        writer.WriteU64(convex.indices.rawBytes);
        writer.WriteDigest(convex.indices.hash);
        const Transform& transform = convex.transform;
        const double values[] = {transform.translation.x, transform.translation.y,
                                 transform.translation.z, transform.rotation.x,
                                 transform.rotation.y,    transform.rotation.z,
                                 transform.rotation.w,    transform.scale.x,
                                 transform.scale.y,       transform.scale.z};
        for (const double value : values) {
            writer.WriteF64(value);
        }
    }

    return writer.Finish();
}

// 너겟 머리다(판, convex 수, convex마다 hull byte 수).
Result<void> WriteNuggetHeader(Span<const Array<uint8>> hulls, Array<uint8>& out) noexcept {
    out.Clear();
    if (auto reserved =
            out.TryReserve(NuggetHeaderFixedBytes + hulls.Size() * NuggetHeaderConvexBytes);
        !reserved) {
        return reserved;
    }

    ByteWriter writer(out);
    writer.WriteU32LE(PhysicsAssetNuggetHeaderVersion);
    writer.WriteU32LE(static_cast<uint32>(hulls.Size()));
    for (const Array<uint8>& hull : hulls) {
        writer.WriteU64LE(hull.Size());
    }

    return writer.Status();
}

// 적중 값을 받아들일 수 있으면 hull byte를 out에 채운다(머리 판·convex 수·값 수·id·크기가 맞을 때 —
// 아니면 false). 오류는 할당 실패뿐이다.
Result<bool> AcceptPhysicsAssetHit(const NuggetCacheGetResult& got, usize convexCount,
                                   Allocator& allocator, Array<Array<uint8>>& out) noexcept {
    if (got.values.IsEmpty() || got.values[0].id != NuggetSccValueId(0, 0)) {
        return Result<bool>::Success(false);
    }

    const Span<const uint8> head = got.values[0].bytes.View();
    if (head.Size() != NuggetHeaderFixedBytes + convexCount * NuggetHeaderConvexBytes) {
        return Result<bool>::Success(false);
    }

    ByteReader reader(head);
    if (reader.ReadU32LE() != PhysicsAssetNuggetHeaderVersion ||
        reader.ReadU32LE() != convexCount) {
        return Result<bool>::Success(false);
    }

    Array<Array<uint8>> hulls(allocator);
    if (auto reserved = hulls.TryReserve(convexCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    usize next = 1;
    for (usize index = 0; index < convexCount; ++index) {
        const uint64 bytes = reader.ReadU64LE();
        Array<uint8> hull(allocator);
        if (bytes != 0) {
            if (next >= got.values.Size()) {
                return Result<bool>::Success(false);
            }

            const NuggetValue& value = got.values[next];
            if (value.id != NuggetSccValueId(0, static_cast<uint32>(next)) ||
                value.bytes.Size() != bytes) {
                return Result<bool>::Success(false);
            }

            if (auto copied = hull.TryAppend(value.bytes.View()); !copied) {
                return Result<bool>::Failure(copied.Error());
            }

            ++next;
        }

        (void)hulls.TryPushBack(Move(hull));
    }

    if (reader.Failed() || next != got.values.Size()) {
        return Result<bool>::Success(false);
    }

    out = Move(hulls);
    return Result<bool>::Success(true);
}

// 두 hull 목록이 같은지다(verify).
bool SameHulls(Span<const Array<uint8>> left, Span<const Array<uint8>> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const Span<const uint8> a = left[index].View();
        const Span<const uint8> b = right[index].View();
        if (a.Size() != b.Size() || !platform::MemoryEquals(a.Data(), b.Data(), a.Size())) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> PhysicsAssetCookProcessor::Cook(CookContext& context) const noexcept {
    using mesh_cook::CookFail;
    using mesh_cook::CookWarn;
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;

    // 1. 대표 에셋과 타입.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<PhysicsAsset>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    if (context.bulkSource == nullptr || context.entry == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    const AssetId assetId = context.entry->id;

    // 2. convex 입력과 body별 convex 수(짧은 Borrow — 점 읽기·hull 굽기는 Borrow 밖).
    Array<PhysicsAssetConvexInput> inputs(allocator);
    Array<usize> bodyConvexes(allocator);
    {
        auto borrowed = registry.Resolve<PhysicsAsset>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const PhysicsAsset& physics = *value.Value();
        // body 수 상한이다(진단 위치의 body 자리 — 정적 메시 LOD 수 상한과 같다). 나머지 규칙
        // 검증(ValidatePhysicsAsset)은 패키지 bulk를 읽는 로드가 한다(쿠킹 문맥은 Package가 아니라
        // bulk source다 — convex 점은 아래 LoadConvexGeometry가 검증한다).
        if (physics.bodies.Size() > PhysicsAssetMaxBodies) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                            physics.bodies.Size());
        }

        if (auto reserved = bodyConvexes.TryReserve(physics.bodies.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (usize body = 0; body < physics.bodies.Size(); ++body) {
            const Array<CollisionConvex>& convexes = physics.bodies[body].geometry.convexes;
            (void)bodyConvexes.TryPushBack(convexes.Size());
            for (usize index = 0; index < convexes.Size(); ++index) {
                if (auto added = inputs.TryPushBack({convexes[index], body, index}); !added) {
                    return CookFail(context, AssetDiagnosticCode::None, added.Error());
                }
            }
        }
    }

    // 3. 너겟(9.9.3절 PH9e4b). 손상 적중은 Reject하고 미적중처럼 굽는다.
    NuggetCache* nuggets = context.nuggets;
    ContentHash sccKey{};
    Array<Array<uint8>> hitHulls(allocator);
    bool hit = false;
    if (nuggets != nullptr) {
        auto localKey = PhysicsAssetLocalKey(context, inputs.View(), physics_);
        if (!localKey) {
            return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
        }

        const NuggetSccMember member{assetId, localKey.Value()};
        auto key = NuggetSccKey(allocator, Span<const NuggetSccMember>(&member, 1), {});
        if (!key) {
            return CookFail(context, AssetDiagnosticCode::None, key.Error());
        }

        sccKey = key.Value();
        lastKey_ = sccKey;
        NuggetCacheGetResult got = nuggets->GetSccMember(NuggetBucketPhysics, sccKey, assetId);
        if (got.failed && nuggets->IsRequired()) {
            return CookFail(context, AssetDiagnosticCode::None,
                            got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
        }

        if (got.status == NuggetStatus::Hit) {
            auto accepted = AcceptPhysicsAssetHit(got, inputs.Size(), allocator, hitHulls);
            if (!accepted) {
                return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
            }

            hit = accepted.Value();
            if (!hit) {
                auto rejected = nuggets->Reject(NuggetBucketPhysics, sccKey, got.digest);
                if (!rejected && nuggets->IsRequired()) {
                    return CookFail(context, AssetDiagnosticCode::None, rejected.Error());
                }
            }
        }
    }

    // 4. 미적중이거나 verify면 convex마다 점을 읽어 구워 hull을 굽는다(실행 중 로드와 같은
    // BakeConvexPoints). bulk를 못 읽으면 원본 오류(InvalidSource), hull 거부는 빈 형상이다.
    Array<Array<uint8>> builtHulls(allocator);
    const bool rebuild = !hit || context.verifyNuggets;
    if (rebuild) {
        if (auto reserved = builtHulls.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (const PhysicsAssetConvexInput& input : inputs) {
            const uint32 setting = PhysicsAssetCookSetting(input.body, input.index);
            ConvexGeometry geometry(allocator);
            CollisionDiagnostic failure;
            if (auto loaded =
                    LoadConvexGeometry(input.convex, *context.bulkSource, geometry, &failure);
                !loaded) {
                return CookFail(context, AssetDiagnosticCode::InvalidSource, loaded.Error(),
                                setting);
            }

            Array<Vec3d> points(allocator);
            bool identity = false;
            if (auto baked = BakeConvexPoints(input.convex, geometry, points, identity); !baked) {
                return CookFail(context, AssetDiagnosticCode::None, baked.Error());
            }

            CookedShape shape(allocator);
            Array<uint8> bytes(allocator);
            ++builds_;
            if (auto made = CookConvexShape(points.View(), physics_, shape); made) {
                bytes = Move(shape.bytes);
            } else if (made.Error() != ErrorCode::InvalidArgument) {
                return CookFail(context, AssetDiagnosticCode::None, made.Error());
            }

            (void)builtHulls.TryPushBack(Move(bytes));
        }

        if (hit && !SameHulls(hitHulls.View(), builtHulls.View())) {
            return CookFail(context, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }
    }

    const Array<Array<uint8>>& hulls = rebuild ? builtHulls : hitHulls;

    // 5. 경고(적중도 같다 — convex 순): 무효 transform은 InvalidSetting(단위 transform으로 구웠다 —
    // BakeConvexPoints 조건), 쿠킹하지 못한 convex는 InvalidSource. 위치는 PhysicsAssetCookSetting.
    for (usize index = 0; index < inputs.Size(); ++index) {
        const PhysicsAssetConvexInput& input = inputs[index];
        const uint32 setting = PhysicsAssetCookSetting(input.body, input.index);
        if (ConvexBakeUsesIdentity(input.convex.transform)) {
            if (auto warned = CookWarn(context, AssetDiagnosticCode::InvalidSetting, setting);
                !warned) {
                return CookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }

        if (hulls[index].IsEmpty()) {
            if (auto warned = CookWarn(context, AssetDiagnosticCode::InvalidSource, setting);
                !warned) {
                return CookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }
    }

    // 6. 쿠킹 값을 채우고 쓰고, 성공·실패 모두 되돌린다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    Result<void> filled = Result<void>::Success();
    {
        auto borrowed = registry.ResolveForWrite<PhysicsAsset>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        PhysicsAsset& physics = *value.Value();
        physics.cookedFormat =
            CurrentCookedShapeFormat(physics_.collisionMarginFraction, physics_.collisionMarginMax);
        usize next = 0;
        for (usize body = 0; filled && body < physics.bodies.Size(); ++body) {
            Array<BulkDataRef>& refs = physics.bodies[body].cookedConvexes;
            refs.Clear();
            filled = refs.TryReserve(bodyConvexes[body]);
            for (usize index = 0; filled && index < bodyConvexes[body]; ++index, ++next) {
                BulkDataRef ref{};
                if (!hulls[next].IsEmpty()) {
                    auto added = bulk.Add(hulls[next].View());
                    if (!added) {
                        filled = Result<void>::Failure(added.Error());
                        break;
                    }

                    ref = added.Value();
                }

                (void)refs.TryPushBack(ref);
            }
        }
    }

    Result<void> written = Result<void>::Success();
    if (filled) {
        CookContext write = context;
        write.bulkSource = &bulk;
        written = WriteCookedPackage(write, 0);
    } else {
        written = CookFail(context, AssetDiagnosticCode::None, filled.Error());
    }

    Result<void> restored = RestorePhysicsAsset(registry, access, asset.Value());
    if (!written) {
        return written;
    }

    if (!restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    // 7. 미적중이면 Put한다(머리, 그 뒤 0이 아닌 hull — 쓰기가 끝난 뒤 byte를 옮긴다). Put 실패는
    // required일 때만 오류다.
    if (nuggets == nullptr || hit) {
        return Result<void>::Success();
    }

    Array<NuggetValue> values(allocator);
    if (auto reserved = values.TryReserve(builtHulls.Size() + 1); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    NuggetValue head(allocator);
    head.id = NuggetSccValueId(0, 0);
    if (auto made = WriteNuggetHeader(builtHulls.View(), head.bytes); !made) {
        return CookFail(context, AssetDiagnosticCode::None, made.Error());
    }

    (void)values.TryPushBack(Move(head));
    for (Array<uint8>& hull : builtHulls) {
        if (hull.IsEmpty()) {
            continue;
        }

        NuggetValue part(allocator);
        part.id = NuggetSccValueId(0, static_cast<uint32>(values.Size()));
        part.bytes = Move(hull);
        (void)values.TryPushBack(Move(part));
    }

    return mesh_cook::PutNuggets(context, sccKey, assetId, values.View(), NuggetBucketPhysics);
}

void PhysicsAssetCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    WriteCookedShapeFormatKey(writer, physics_);
}

Result<void>
PhysicsAssetCookProcessor::SetPhysicsSettings(const PhysicsSettings& settings) noexcept {
    if (auto valid = PhysicsSettings::Validate(settings); !valid) {
        return valid;
    }

    physics_ = settings;
    return Result<void>::Success();
}

Result<void> ConfigurePhysicsAssetCookPhysics(PhysicsAssetCookProcessor& processor,
                                              const config::ConfigContext* settings) noexcept {
    auto physics =
        cook_physics::FindCookPhysicsSettings(settings, LogPhysicsAssetCook, "physics asset");
    if (!physics) {
        return Result<void>::Failure(physics.Error());
    }

    if (auto set = processor.SetPhysicsSettings(*physics.Value()); !set) {
        Log::Error(LogPhysicsAssetCook, "The project physics settings are invalid ({Error})",
                   ErrorCodeName(set.Error()));
        return set;
    }

    return Result<void>::Success();
}

Result<void> RegisterPhysicsAssetCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<PhysicsAsset>(),
                          *static_cast<const PhysicsAssetCookProcessor*>(state));
}

} // namespace rocks
