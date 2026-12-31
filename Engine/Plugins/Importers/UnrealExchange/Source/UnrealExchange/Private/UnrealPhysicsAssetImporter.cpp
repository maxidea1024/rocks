#include "ExchangeImporterCommon.h"
#include "ExchangePhysicsAsset.h"

#include <AssetDatabase/AssetImportBulk.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealPhysicsAssetImporter.h>

// 교환 물리 에셋 A2f 임포터다(Docs/Design/UnrealExchange 22.2절, 10.6절 5–8번).

namespace rocks {

namespace unreal_physics_asset_import {

// 임포터 id·버전이다(22.2절 1번 — 명세에 적은 값).
constexpr Guid ImporterId{0xd80af908ecfc4191ull, 0xb0401081f9c6eabcull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

// 변환한 값 하나를 출력에 쓰는 문맥이다.
struct OutputWriter {
    AssetImportContext& context;
    ObjectHandle output;
    Allocator& allocator;

    // body의 물리 재질을 연다(빈 id는 빈 handle).
    Result<ObjectHandle> OpenMaterial(AssetId id, uint64 body) noexcept {
        if (id.IsNull()) {
            return Result<ObjectHandle>::Success(ObjectHandle{});
        }

        auto opened = context.OpenAsset(id);
        if (!opened) {
            return opened;
        }

        auto type = context.Registry().AcquireType(context.Access(), opened.Value());
        if (!type) {
            return Result<ObjectHandle>::Failure(type.Error());
        }

        if (!type.Value().IsA(TypeIdOf<PhysicalMaterial>())) {
            (void)context.Fail(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, body);
            return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
        }

        return opened;
    }

    // body의 볼록 형상 점·index를 출력 패키지 bulk로 옮긴다.
    Result<void> StoreConvexes(ExchangePhysicsBody& body, uint64 number) noexcept {
        for (usize index = 0; index < body.convexes.Size(); ++index) {
            MemoryBulkSource bulk(allocator);
            CollisionConvex& convex = body.geometry.convexes[index];
            CollisionDiagnostic failure;
            if (auto stored = StoreConvexGeometry(body.convexes[index], bulk, convex, &failure);
                !stored) {
                if (stored.Error() == ErrorCode::OutOfMemory ||
                    failure.issue == CollisionIssue::None) {
                    return stored;
                }

                return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData,
                                    number);
            }

            if (auto moved = TransferImportBulk(context, output, bulk, convex.vertices, allocator);
                !moved) {
                return moved;
            }

            if (auto moved = TransferImportBulk(context, output, bulk, convex.indices, allocator);
                !moved) {
                return moved;
            }
        }

        return Result<void>::Success();
    }

    // 출력의 모든 필드를 값으로 다시 쓴다(재임포트도 새 임포트와 같은 결과). materials는 body
    // 순서다.
    Result<void> Write(PhysicsAsset& asset, ExchangePhysicsAsset& values,
                       Span<const ObjectHandle> materials) noexcept {
        ObjectRegistry& registry = context.Registry();
        const ObjectAccessContext& access = context.Access();
        if (auto cleared = registry.ClearElements(access, output, asset.bodies); !cleared) {
            return cleared;
        }

        for (usize index = 0; index < values.bodies.Size(); ++index) {
            auto added = registry.AddElement(access, output, asset.bodies);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            ExchangePhysicsBody& source = values.bodies[index];
            PhysicsAssetBody& body = asset.bodies[added.Value()];
            body.boneName = source.boneName;
            body.physicsType = source.physicsType;
            body.collisionResponse = source.collisionResponse;
            body.considerForBounds = source.considerForBounds;
            body.skipScaleFromAnimation = source.skipScaleFromAnimation;
            body.geometry = Move(source.geometry);
            body.settings = Move(source.settings);
            body.physicalAnimationProfiles = Move(source.profiles);
            if (auto set = registry.SetElementReference(access, output, asset.bodies, added.Value(),
                                                        body.physicalMaterial, materials[index]);
                !set) {
                return set;
            }
        }

        asset.constraints = Move(values.constraints);
        asset.collisionDisabledPairs = Move(values.disabledPairs);
        asset.notForDedicatedServer = values.notForDedicatedServer;
        asset.cookedFormat = CookedShapeFormat{};
        return Result<void>::Success();
    }

    // 쓴 에셋을 런타임과 같은 규칙으로 검증한다(덤프 값 위반은 CorruptData).
    Result<void> Validate(const PhysicsAsset& asset) noexcept {
        ObjectRegistry& registry = context.Registry();
        auto outermost = registry.GetOutermost(context.Access(), output);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        auto package = registry.Resolve<Package>(context.Access(), outermost.Value());
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        auto value = package.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        PhysicsAssetDiagnostic failure;
        auto valid = ValidatePhysicsAsset(asset, *value.Value(), allocator, &failure);
        // 할당 실패도 issue(BodyGeometry)와 함께 온다. 덤프가 틀린 것이 아니므로 그대로 돌려준다.
        if (valid || valid.Error() == ErrorCode::OutOfMemory ||
            failure.issue == PhysicsAssetIssue::None) {
            return valid;
        }

        const uint64 detail = failure.index == PhysicsAssetNoIndex ? 0 : failure.index;
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, detail);
    }
};

} // namespace unreal_physics_asset_import

UnrealPhysicsAssetImporter::UnrealPhysicsAssetImporter() noexcept {
    using namespace unreal_physics_asset_import;
    info_.id = ImporterId;
    info_.name = UnrealPhysicsAssetImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<PhysicsAsset>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealPhysicsAssetImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_physics_asset_import;
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    if (registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::PhysicsAsset, asset,
                                                        options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(물리 에셋 문서는 blob이 없다 — 쓰지 않는 blob 원본을 거부하려고 모은다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 값 변환은 출력을 만들기 전에 끝낸다(덤프 내용 오류면 출력이 없다).
    ExchangeMeshFailure failure;
    Array<ExchangeSettingWarning> warnings(allocator);
    exchange_detail::ExchangeMeshContext reading{
        failure,           allocator, registry, context.Access(), &options->references,
        *registry.Names(), warnings};
    ExchangePhysicsAsset values(allocator);
    if (auto read = ReadExchangePhysicsAsset(reading, asset, values); !read) {
        return exchange_detail::FailTranslation(context, failure.code, read.Error(),
                                                failure.detail);
    }

    if (auto warned = exchange_detail::ForwardSettingWarnings(context, warnings.View()); !warned) {
        return warned;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    OutputWriter writer{context, output.Value(), allocator};
    Array<ObjectHandle> materials(allocator);
    for (usize index = 0; index < values.bodies.Size(); ++index) {
        auto material = writer.OpenMaterial(values.bodies[index].physicalMaterial, index);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        if (auto pushed = materials.TryPushBack(material.Value()); !pushed) {
            return pushed;
        }

        if (auto stored = writer.StoreConvexes(values.bodies[index], index); !stored) {
            return stored;
        }
    }

    {
        auto borrowed = registry.ResolveForWrite<PhysicsAsset>(context.Access(), output.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto written = writer.Write(*value.Value(), values, materials.View()); !written) {
            return written;
        }

        if (auto valid = writer.Validate(*value.Value()); !valid) {
            return valid;
        }
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
