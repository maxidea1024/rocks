#include "ExchangeImporterCommon.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Collision/BodyMaterial.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <UnrealExchange/ExchangePhysicalMaterialSettings.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealPhysicalMaterialImporter.h>

// 교환 물리 재질 A2f 임포터다(Docs/Design/UnrealExchange 19.2절, 10.6절 5–8번).

namespace rocks {

namespace unreal_physical_material_import {

// 임포터 id·버전이다(19.2절 1번 — 명세에 적은 값).
constexpr Guid ImporterId{0x5d0b7a3e91c84f62ull, 0xa4e1c07b2f9d6853ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
// UE EPhysicalSurface 값 이름이다(SurfaceType_Default = 0, SurfaceType<N> = N).
constexpr StringView SurfaceDefaultName = "SurfaceType_Default";
constexpr StringView SurfacePrefix = "SurfaceType";
constexpr StringView SurfaceTypeKey = "SurfaceType";
constexpr uint32 DecimalBase = 10;

// 출력의 모든 필드를 UE 기본값(= Rocks 기본값)으로 되돌린다(19.2절 5번 — 재임포트가 옛 값을 남기지
// 않게).
void ResetToDefaults(PhysicalMaterial& material) noexcept {
    material.friction = static_cast<float>(DefaultPhysicalMaterialFriction);
    material.staticFriction = static_cast<float>(DefaultPhysicalMaterialStaticFriction);
    material.restitution = static_cast<float>(DefaultPhysicalMaterialRestitution);
    material.density = static_cast<float>(DefaultPhysicalMaterialDensity);
    material.raiseMassToPower = static_cast<float>(DefaultPhysicalMaterialRaiseMassToPower);
    material.frictionCombineMode = CombineMode::Average;
    material.restitutionCombineMode = CombineMode::Average;
    material.sleepLinearVelocityThreshold = DefaultSleepLinearVelocityThreshold;
    material.sleepAngularVelocityThreshold = DefaultSleepAngularVelocityThreshold;
    material.sleepCounterThreshold = DefaultSleepCounterThreshold;
    material.surfaceType = DefaultPhysicalSurface;
}

// 출력의 PhysicalMaterial을 쓰기로 빌려 action을 부른다.
template <typename Action>
Result<void> WithMaterial(AssetImportContext& context, ObjectHandle output,
                          Action&& action) noexcept {
    auto borrowed = context.Registry().ResolveForWrite<PhysicalMaterial>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return action(*value.Value());
}

} // namespace unreal_physical_material_import

bool ParseExchangePhysicalSurface(StringView name, uint8& out) noexcept {
    using namespace unreal_physical_material_import;
    if (name == SurfaceDefaultName) {
        out = DefaultPhysicalSurface;
        return true;
    }

    if (!name.StartsWith(SurfacePrefix, StringComparison::CaseSensitive) ||
        name.ByteCount() == SurfacePrefix.ByteCount()) {
        return false;
    }

    const StringView digits =
        name.SliceBytes(SurfacePrefix.ByteCount(), name.ByteCount() - SurfacePrefix.ByteCount());
    if (digits.Data()[0] == '0') {
        return false;
    }

    uint32 value = 0;
    for (usize index = 0; index < digits.ByteCount(); ++index) {
        const char digit = digits.Data()[index];
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * DecimalBase + static_cast<uint32>(digit - '0');
        if (value > MaxPhysicalSurface) {
            return false;
        }
    }

    out = static_cast<uint8>(value);
    return true;
}

UnrealPhysicalMaterialImporter::UnrealPhysicalMaterialImporter() noexcept {
    using namespace unreal_physical_material_import;
    info_.id = ImporterId;
    info_.name = UnrealPhysicalMaterialImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<PhysicalMaterial>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealPhysicalMaterialImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_physical_material_import;
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::PhysicalMaterial,
                                                        asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(물리 재질 문서는 blob이 없다 — 쓰지 않는 blob 원본을 거부하려고 모은다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // SurfaceType은 출력을 만들기 전에 본다(덤프 내용 오류면 출력이 없다 — 19.2절 1·3번).
    constexpr uint64 surfaceRow =
        static_cast<uint64>(ExchangePhysicalMaterialSettingRow::SurfaceType);
    uint8 surface = DefaultPhysicalSurface;
    const JsonValue surfaceValue = asset.settings.Find(SurfaceTypeKey);
    if (surfaceValue.IsValid() &&
        (!surfaceValue.IsString() ||
         !ParseExchangePhysicalSurface(surfaceValue.GetString(), surface))) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, surfaceRow);
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // 5. 출력 초기화(재임포트도 새 임포트와 같은 결과).
    if (auto reset = WithMaterial(context, output.Value(),
                                  [](PhysicalMaterial& material) noexcept {
                                      ResetToDefaults(material);
                                      return Result<void>::Success();
                                  });
        !reset) {
        return reset;
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(context, asset, *options,
                                                              ExchangePhysicalMaterialSettingRows(),
                                                              output.Value(), allocator);
        !applied) {
        return applied;
    }

    // 표면 번호와 검증(덤프 값 위반은 CorruptData — 19.2절 4번).
    bool invalid = false;
    if (auto checked = WithMaterial(context, output.Value(),
                                    [&](PhysicalMaterial& material) noexcept {
                                        material.surfaceType = surface;
                                        invalid = !material.Validate();
                                        return Result<void>::Success();
                                    });
        !checked) {
        return checked;
    }

    if (invalid) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
