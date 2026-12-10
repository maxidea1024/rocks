#include <MeshTools/PhysicsAssetCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <Core/Diagnostics/Log.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsShapeCook.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetBody.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>

#include "CookPhysicsSettings.h"
#include "MeshCookCommon.h"

// physics asset 쿠킹 처리기다(Docs/Design/PhysicsModule 9.9.3절 PH9e4).
namespace rocks {

namespace {

constexpr LogCategory LogPhysicsAssetCook{"PhysicsAssetCook"};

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

    if (context.bulkSource == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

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

    // 3. convex마다 점을 읽어 구워 hull을 굽는다(실행 중 로드와 같은 BakeConvexPoints). bulk를 못
    // 읽으면 원본 오류(InvalidSource), hull 거부는 경고와 빈 형상이다.
    Array<Array<uint8>> hulls(allocator);
    if (auto reserved = hulls.TryReserve(inputs.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (const PhysicsAssetConvexInput& input : inputs) {
        const uint32 setting = PhysicsAssetCookSetting(input.body, input.index);
        ConvexGeometry geometry(allocator);
        CollisionDiagnostic failure;
        if (auto loaded = LoadConvexGeometry(input.convex, *context.bulkSource, geometry, &failure);
            !loaded) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource, loaded.Error(), setting);
        }

        Array<Vec3d> points(allocator);
        bool identity = false;
        if (auto baked = BakeConvexPoints(input.convex, geometry, points, identity); !baked) {
            return CookFail(context, AssetDiagnosticCode::None, baked.Error());
        }

        if (identity) {
            if (auto warned = CookWarn(context, AssetDiagnosticCode::InvalidSetting, setting);
                !warned) {
                return CookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }

        CookedShape shape(allocator);
        Array<uint8> bytes(allocator);
        if (auto made = CookConvexShape(points.View(), physics_, shape); made) {
            bytes = Move(shape.bytes);
        } else if (made.Error() == ErrorCode::InvalidArgument) {
            if (auto warned = CookWarn(context, AssetDiagnosticCode::InvalidSource, setting);
                !warned) {
                return CookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        } else {
            return CookFail(context, AssetDiagnosticCode::None, made.Error());
        }

        (void)hulls.TryPushBack(Move(bytes));
    }

    // 4. 쿠킹 값을 채우고 쓰고, 성공·실패 모두 되돌린다.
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

    return Result<void>::Success();
}

void PhysicsAssetCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    cook_physics::WriteCookedShapeFormatKey(writer, physics_);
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
