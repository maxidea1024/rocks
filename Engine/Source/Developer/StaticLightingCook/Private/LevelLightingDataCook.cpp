#include <StaticLightingCook/LevelLightingDataCook.h>

#include <AssetRuntime/OutermostPackage.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <Texture/Texture.generated.h>

#include "LightingTextureRoles.h"

namespace rocks {

namespace {

using static_lighting_cook::AtlasSlot;
using static_lighting_cook::AtlasSlotRole;
using static_lighting_cook::LightingTextureRole;
using static_lighting_cook::LightmapAtlasSlotCount;
using static_lighting_cook::LogStaticLightingCook;
using static_lighting_cook::RoleCooked;
using static_lighting_cook::RoleOfTagKey;
using static_lighting_cook::RoleTagKey;

// 쿠킹이 null로 바꿀 atlas 칸 하나다(되돌릴 원래 대상을 쥔다).
struct LightingSlotClear {
    usize atlas = 0;
    uint32 slot = 0;
    ObjectHandle previous{};
};

// atlas 칸 하나의 텍스처다(Validate 뒤 읽은 값).
struct LightingSlotTexture {
    usize atlas = 0;
    uint32 slot = 0;
    ObjectHandle texture{};
};

Result<void> LightingCookFail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                              AssetId related = {}) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
    }

    return Result<void>::Failure(error);
}

// 경고 StaleIndexTags(related = texture)를 넣는다. 같은 텍스처는 한 번만이다. 오류: OutOfMemory.
Result<void> PushStaleTagWarning(CookContext& context, AssetId texture) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    for (const CookDiagnostic& existing : *context.warnings) {
        if (existing.code == AssetDiagnosticCode::StaleIndexTags &&
            existing.asset == context.entry->id && existing.related == texture) {
            return Result<void>::Success();
        }
    }

    CookDiagnostic warning;
    warning.code = AssetDiagnosticCode::StaleIndexTags;
    warning.warning = true;
    warning.asset = context.entry->id;
    warning.related = texture;
    return context.warnings->TryPushBack(warning);
}

// entry에 (key, texture) 태그가 있는지다(값이 AssetId가 아닌 태그는 건너뛴다).
bool HasLightingRoleTag(const AssetIndexEntry& entry, StringView key, AssetId texture) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != key) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (id && id.Value() == texture) {
            return true;
        }
    }

    return false;
}

// 대상을 검증하고 텍스처가 있는 atlas 칸을 모은다. 오류(진단은 context.failure):
// LevelLightingData가 아님 TypeMismatch, Validate 위반 CorruptPackage, Registry·할당 오류.
Result<void> ReadLightingSlots(CookContext& context, ObjectHandle asset,
                               Array<LightingSlotTexture>& out) noexcept {
    auto borrowed = context.registry->Resolve<LevelLightingData>(context.access, asset);
    if (!borrowed) {
        return LightingCookFail(context,
                                borrowed.Error() == ErrorCode::TypeMismatch
                                    ? AssetDiagnosticCode::TypeMismatch
                                    : AssetDiagnosticCode::None,
                                borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return LightingCookFail(context, AssetDiagnosticCode::None, pointer.Error());
    }

    const LevelLightingData& data = *pointer.Value();
    if (auto valid = data.Validate(); !valid) {
        return LightingCookFail(context, AssetDiagnosticCode::CorruptPackage, valid.Error());
    }

    for (usize index = 0; index < data.atlases.Size(); ++index) {
        for (uint32 slot = 0; slot < LightmapAtlasSlotCount; ++slot) {
            const ObjectHandle texture = AtlasSlot(data.atlases[index], slot).Handle();
            if (texture.IsNull()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(LightingSlotTexture{index, slot, texture}); !pushed) {
                return LightingCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    return Result<void>::Success();
}

// clears의 칸을 target(cleared면 null, 아니면 previous)으로 쓴다. count개까지만 쓴다. 실패하면
// 그 오류다(앞서 쓴 칸은 호출자가 되돌린다).
Result<void> WriteLightingSlots(CookContext& context, ObjectHandle asset,
                                Span<const LightingSlotClear> clears, bool cleared,
                                usize& written) noexcept {
    written = 0;
    auto borrowed = context.registry->ResolveForWrite<LevelLightingData>(context.access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelLightingData& data = *pointer.Value();
    for (const LightingSlotClear& clear : clears) {
        const ObjectHandle target = cleared ? ObjectHandle{} : clear.previous;
        if (auto set = context.registry->SetElementReference(
                context.access, asset, data.atlases, clear.atlas,
                AtlasSlot(data.atlases[clear.atlas], clear.slot), target);
            !set) {
            return set;
        }

        ++written;
    }

    return Result<void>::Success();
}

} // namespace

CookDependencyRule LevelLightingDataCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry& entry, const TargetProfile& profile,
    const PackageDependencyEntry& dependency) const noexcept {
    if (dependency.kind != PackageDependencyKind::Hard) {
        return CookDependencyRule::Default;
    }

    bool dropped = false;
    bool kept = false;
    for (const PackageTag& tag : entry.tags) {
        const LightingTextureRole role = RoleOfTagKey(tag.key.View());
        if (role == LightingTextureRole::None) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (!id || !(id.Value() == dependency.asset)) {
            continue;
        }

        if (RoleCooked(role, profile)) {
            kept = true;
        } else {
            dropped = true;
        }
    }

    return dropped && !kept ? CookDependencyRule::Skip : CookDependencyRule::Default;
}

Result<void> LevelLightingDataCookProcessor::Cook(CookContext& context) const noexcept {
    if (context.allocator == nullptr || context.registry == nullptr || context.entry == nullptr ||
        context.profile == nullptr) {
        return LightingCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    auto representative = registry.FindChild(context.access, context.package, StringView());
    if (!representative) {
        return LightingCookFail(context, AssetDiagnosticCode::None, representative.Error());
    }

    const ObjectHandle asset = representative.Value();
    Array<LightingSlotTexture> textures(allocator);
    if (auto read = ReadLightingSlots(context, asset, textures); !read) {
        return read;
    }

    // 칸마다 프로파일 역할과 색인 판정을 대조한다(Borrow 밖 — 바깥 끝 조회).
    Array<LightingSlotClear> clears(allocator);
    for (const LightingSlotTexture& texture : textures) {
        auto id = OutermostPackageId(registry, context.access, texture.texture);
        if (!id) {
            return LightingCookFail(context, AssetDiagnosticCode::None, id.Error());
        }

        const bool cooked = RoleCooked(AtlasSlotRole(texture.slot), *context.profile);
        // 패키지 밖 객체나 이 패키지 안 텍스처는 의존 간선이 아니다(판정할 것이 없다).
        const bool external = !id.Value().IsNull() && !(id.Value() == context.entry->id);
        const CookDependencyRule rule =
            external ? ClassifyCookDependency(
                           *context.entry, *context.profile,
                           PackageDependencyEntry{id.Value(), PackageDependencyKind::Hard})
                     : CookDependencyRule::Default;
        if (cooked) {
            // 남기는 텍스처를 대상 계산이 뺐다(태그가 자료보다 많다 — 다시 저장해야 한다).
            if (rule == CookDependencyRule::Skip) {
                return LightingCookFail(context, AssetDiagnosticCode::MissingDependency,
                                        ErrorCode::NotFound, id.Value());
            }

            continue;
        }

        // 이 역할의 태그 쌍이 없으면 색인이 낡았다(켜진 역할에 바르게 태그되어 남는 텍스처는
        // 경고가 아니다).
        if (external && rule == CookDependencyRule::Default &&
            !HasLightingRoleTag(*context.entry, RoleTagKey(AtlasSlotRole(texture.slot)),
                                id.Value())) {
            if (auto warned = PushStaleTagWarning(context, id.Value()); !warned) {
                return LightingCookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }

        if (auto pushed =
                clears.TryPushBack(LightingSlotClear{texture.atlas, texture.slot, texture.texture});
            !pushed) {
            return LightingCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 꺼진 역할의 칸을 null로 쓰고, 기본 쓰기 뒤 성공·실패 모두 되돌린다.
    usize written = 0;
    if (auto cleared = WriteLightingSlots(context, asset, clears.View(), true, written); !cleared) {
        usize restoredCount = 0;
        auto restored = WriteLightingSlots(context, asset, clears.View().Slice(0, written), false,
                                           restoredCount);
        if (!restored) {
            Log::Error(LogStaticLightingCook,
                       "Lighting data {Asset} cook could not restore the editor atlas references "
                       "after a failed write ({Error}); the open editor package is no longer "
                       "valid",
                       context.entry->id.value, ErrorCodeName(restored.Error()));
        }

        return LightingCookFail(context, AssetDiagnosticCode::None, cleared.Error());
    }

    ErrorCode writeError = ErrorCode::None;
    if (auto cooked = WriteCookedPackage(context, 0); !cooked) {
        writeError = cooked.Error();
    }

    usize restoredCount = 0;
    if (auto restored = WriteLightingSlots(context, asset, clears.View(), false, restoredCount);
        !restored) {
        Log::Error(LogStaticLightingCook,
                   "Lighting data {Asset} cook could not restore the editor atlas references after "
                   "writing ({Error}); the open editor package now holds cooked values and must be "
                   "closed without saving",
                   context.entry->id.value, ErrorCodeName(restored.Error()));
        return LightingCookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    if (writeError != ErrorCode::None) {
        return Result<void>::Failure(writeError);
    }

    return Result<void>::Success();
}

Result<void> RegisterLevelLightingDataCookProcessor(void* state,
                                                    CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(GeneratedType<LevelLightingData>::Id(),
                          *static_cast<const LevelLightingDataCookProcessor*>(state));
}

} // namespace rocks
