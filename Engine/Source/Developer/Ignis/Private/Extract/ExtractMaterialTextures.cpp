#include "../Texture/CheckBakeTexture.h"
#include "../Texture/TextureInputDigest.h"
#include "../Validity/PassingFailure.h"
#include "Cache/BakeExtractCache.h"
#include "Cache/NoteRead.h"
#include "ExtractGameLane.h"
#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashMap.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCook/MaterialTextureKind.h>
#include <Object/ObjectRegistry.h>
#include <Texture/RenderTargetTexture.h>

// 머티리얼 텍스처 검사다(Docs/Design/Ignis 14.9.4절 "검사와 빌드를 나눈다" — 결정 IGD58): 조합마다
// 굽기가 닿는 slot(BakeMaterialScan::textures)의 텍스처를 한 번씩 검사하고, slot의 검사 결과 번호와
// 크기를 채운다. byte는 읽지 않는다. 텍스처를 여는 일만 창구에 맡긴다.
namespace rocks::bake_extract {

namespace extract_material_textures {

namespace {

// slot 하나의 검사 결과다: 이유가 0이면 쓸 수 있고 source가 검사 결과 번호다.
struct SlotCheck {
    uint64 reason = 0;
    AssetDiagnosticCode cause = AssetDiagnosticCode::None;
    uint32 source = bake_material::NoBakeTextureSource;

    uint64 Detail() const noexcept {
        return MaterialTextureFailureDetail(reason, cause);
    }
};

uint64 ReasonOf(bake_texture::BakeTextureProblem problem) noexcept {
    using bake_texture::BakeTextureProblem;
    switch (problem) {
    case BakeTextureProblem::None:
        return 0;
    case BakeTextureProblem::WrongClass:
        return MaterialTextureWrongClass;
    case BakeTextureProblem::RenderTarget:
        return MaterialTextureRenderTarget;
    case BakeTextureProblem::NoData:
        return MaterialTextureNoData;
    case BakeTextureProblem::CannotBuild:
        return MaterialTextureCannotBuild;
    }

    return MaterialTextureCannotBuild;
}

// 검사 단계의 공유 값이다.
struct TexturePass {
    ExtractState& state;
    // 텍스처 → ExtractState::materialTextureChecks 번호다.
    HashMap<AssetId, uint32, SeededHash<AssetId>> index;
};

// record의 번역이 닿는 텍스처를 목록에 더한다.
Result<void> ListTextures(TexturePass& pass, const MaterialRecord& record) noexcept {
    if (!record.values) {
        return Result<void>::Success();
    }

    Allocator& allocator = pass.state.allocator;
    Array<MaterialTextureCheck>& checks = pass.state.materialTextureChecks;
    const MaterialTranslationRecord& translation = *pass.state.translations[record.translation];
    for (const bake_material::BakeScanTexture& scanned : translation.scan.textures) {
        const AssetId texture = record.values->slotTextures[scanned.slot];
        if (texture.IsNull() || pass.index.Find(texture) != nullptr) {
            continue;
        }

        const uint32 number = static_cast<uint32>(checks.Size());
        if (auto pushed = checks.TryPushBack(MaterialTextureCheck(texture, allocator)); !pushed) {
            return pushed;
        }

        if (auto inserted = pass.index.Insert(texture, number); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    return Result<void>::Success();
}

// 텍스처를 열어 검사한다(창구의 일). 못 쓰는 텍스처는 check에 남긴다. 오류: 할당 실패, 해시를
// 만들지 못함.
Result<void> CheckTexture(ExtractState& state, ExtractGame& game,
                          MaterialTextureCheck& check) noexcept {
    const auto unavailable = [&](ErrorCode error) noexcept {
        check.unavailable = true;
        check.isPassing = bake_validity::IsPassingFailure(error);
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    };
    auto package = game.Open(check.texture);
    if (!package) {
        return unavailable(package.Error());
    }

    ObjectRegistry& registry = game.packages.Registry();
    const ObjectAccessContext access = game.packages.Access();
    auto texture = registry.FindChild(access, package.Value(), "");
    if (!texture) {
        return unavailable(texture.Error());
    }

    {
        auto type = registry.AcquireType(access, texture.Value());
        if (!type) {
            return unavailable(type.Error());
        }

        if (!MaterialTextureKindOf(type.Value(), check.kind)) {
            check.kind = material::IrTextureKind::None;
            return Result<void>::Success();
        }

        TextureDimension dimension = TextureDimension::Texture2D;
        check.renderTarget = RenderTargetDimensionOf(type.Value(), dimension);
        if (check.renderTarget) {
            return Result<void>::Success();
        }
    }

    if (auto described = bake_texture::DescribeBakeTexture(
            state.allocator, game.packages, state.profile, texture.Value(), check.source);
        !described || check.source.failure.failed) {
        check.isPassing = check.source.failure.isPassing;
        return described;
    }

    auto digest = bake_texture::TextureInputDigest(state.allocator, game.packages, check.source);
    if (!digest) {
        return Result<void>::Failure(digest.Error());
    }

    check.digest = digest.Value();
    return Result<void>::Success();
}

// 텍스처를 검사하고, 읽은 판과 기댄 에셋을 적는다.
Result<void> ReadTexture(ExtractState& state, ExtractGame& game,
                         MaterialTextureCheck& check) noexcept {
    if (auto checked = CheckTexture(state, game, check); !checked) {
        return checked;
    }

    if (auto noted = NoteRead(state, game, check.texture, check.dependencies); !noted) {
        return noted;
    }

    if (auto noted = NoteRead(state, game, check.source.compositePackage, check.dependencies);
        !noted) {
        return noted;
    }

    check.isComplete = true;
    return Result<void>::Success();
}

// 검사 결과를 처음 쓰는 slot이 번호를 매겨 추출 상태로 옮긴다. 원본 없는 텍스처는 그 조합에
// IGN023을 낸다.
Result<void> AddSource(ExtractState& state, const MaterialRecord& record,
                       MaterialTextureCheck& check, Guid node) noexcept {
    if (check.source.cooked && !check.source.failure.failed) {
        if (auto added = AddMaterialDiagnostic(
                state, record, IgnisDiagnosticCode::TextureSourceMissing,
                IgnisDiagnosticSeverity::Warning, MaterialTextureDetail, node);
            !added) {
            return added;
        }
    }

    const auto number = static_cast<uint32>(state.materialTextures.Size());
    if (auto pushed = state.materialTextures.TryPushBack(Move(check.source)); !pushed) {
        return pushed;
    }

    check.number = number;
    return state.materialTextureDigests.TryPushBack(check.digest);
}

// slot의 텍스처를 쓸 수 있는지 가른다. 오류: 할당 실패.
Result<SlotCheck> CheckSlot(TexturePass& pass, const MaterialRecord& record,
                            const material::IrTexture& slot, const AssetId& texture,
                            Guid node) noexcept {
    ExtractState& state = pass.state;
    SlotCheck result;
    if (texture.IsNull()) {
        // 에디터 패키지 집합은 없는 의존을 null로 잇는다. 기본 텍스처의 id가 있는데 비면 열 수 없는
        // 것이다.
        const bool empty = slot.defaultAsset == Guid{};
        result.reason = empty ? MaterialTextureEmptySlot : MaterialTextureCannotBuild;
        result.cause = empty ? AssetDiagnosticCode::None : AssetDiagnosticCode::MissingDependency;
        return Result<SlotCheck>::Success(result);
    }

    MaterialTextureCheck& check = state.materialTextureChecks[*pass.index.Find(texture)];
    state.hasPassingFailure = state.hasPassingFailure || check.isPassing;
    if (check.unavailable) {
        result.reason = MaterialTextureCannotBuild;
        return Result<SlotCheck>::Success(result);
    }

    const bake_texture::BakeTextureCheck classCheck =
        bake_texture::CheckBakeTextureClass(slot.kind, check.kind, check.renderTarget);
    if (!classCheck.IsUsable()) {
        result.reason = ReasonOf(classCheck.problem);
        return Result<SlotCheck>::Success(result);
    }

    if (check.number == bake_material::NoBakeTextureSource) {
        if (auto added = AddSource(state, record, check, node); !added) {
            return Result<SlotCheck>::Failure(added.Error());
        }
    }

    const bake_texture::BakeTextureCheck sourceCheck =
        bake_texture::CheckBakeTextureSource(slot.kind, state.materialTextures[check.number]);
    if (!sourceCheck.IsUsable()) {
        result.reason = ReasonOf(sourceCheck.problem);
        result.cause = sourceCheck.cause;
        return Result<SlotCheck>::Success(result);
    }

    result.source = check.number;
    return Result<SlotCheck>::Success(result);
}

// 텍스처 자리들에 slot과 같은 자리이거나 같은 텍스처이면서 자료를 얻지 못한 것이 있는지다.
bool HasFailed(const material::IrModule& module, const bake_material::BakeMaterialValues& values,
               Span<const bake_material::BakeScanTexture> textures, const material::IrTexture& slot,
               const AssetId& texture) noexcept {
    for (const bake_material::BakeScanTexture& scanned : textures) {
        if (values.slotSources[scanned.slot] != bake_material::NoBakeTextureSource) {
            continue;
        }

        const material::IrTexture& other = module.Textures()[scanned.slot];
        const bool sameSlot = other.source == slot.source && other.id == slot.id;
        const bool sameTexture = !texture.IsNull() && texture == values.slotTextures[scanned.slot];
        if (sameSlot || sameTexture) {
            return true;
        }
    }

    return false;
}

// surface는 같은 재질을 표면으로 번역해 이미 해석한 기록이다(없으면 null). 거기서 알린 텍스처는
// 다시 알리지 않는다. 진단은 재질과 텍스처마다 하나다.
Result<void> ResolveRecord(TexturePass& pass, MaterialRecord& record,
                           const MaterialRecord* surface = nullptr) noexcept {
    ExtractState& state = pass.state;
    if (!record.values) {
        return Result<void>::Success();
    }

    bake_material::BakeMaterialValues& values = *record.values;
    const MaterialTranslationRecord& translation = *state.translations[record.translation];
    const material::IrModule& module = translation.translation.module;
    const usize slots = values.slotTextures.Size();
    if (auto sized = values.slotSources.TryResize(slots); !sized) {
        return sized;
    }

    if (auto sized = values.slotExtents.TryResize(slots); !sized) {
        return sized;
    }

    for (usize slot = 0; slot < slots; ++slot) {
        values.slotSources[slot] = bake_material::NoBakeTextureSource;
        values.slotExtents[slot] = material::MaterialTextureExtent{};
    }

    const Span<const bake_material::BakeScanTexture> textures = translation.scan.textures.View();
    for (usize index = 0; index < textures.Size(); ++index) {
        const bake_material::BakeScanTexture& texture = textures[index];
        auto check = CheckSlot(pass, record, module.Textures()[texture.slot],
                               values.slotTextures[texture.slot], texture.node);
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        if (check.Value().reason == 0) {
            const uint32 source = check.Value().source;
            values.slotSources[texture.slot] = source;
            values.slotExtents[texture.slot] = state.materialTextures[source].Extent();
            continue;
        }

        const material::IrTexture& slot = module.Textures()[texture.slot];
        const AssetId& asset = values.slotTextures[texture.slot];
        if (HasFailed(module, values,
                      Span<const bake_material::BakeScanTexture>(textures.Data(), index), slot,
                      asset)) {
            continue;
        }

        if (surface != nullptr) {
            const MaterialTranslationRecord& base = *state.translations[surface->translation];
            if (HasFailed(base.translation.module, *surface->values, base.scan.textures.View(),
                          slot, asset)) {
                continue;
            }
        }

        if (auto added = AddMaterialDiagnostic(
                state, record, IgnisDiagnosticCode::MaterialTextureMissing,
                IgnisDiagnosticSeverity::Error, check.Value().Detail(), texture.node);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 간직한 검사를 넣고, 없는 것의 번호를 missing에 더한다.
Result<void> TakeKept(ExtractState& state, Array<uint32>& missing) noexcept {
    for (uint32 number = 0; number < state.materialTextureChecks.Size(); ++number) {
        MaterialTextureCheck& check = state.materialTextureChecks[number];
        Optional<MaterialTextureCheck> kept;
        if (state.cache != nullptr) {
            kept = state.cache->materialTextures.Take(check.texture);
        }

        if (!kept.HasValue()) {
            if (auto pushed = missing.TryPushBack(number); !pushed) {
                return pushed;
            }

            continue;
        }

        check = Move(kept.Value());
        if (auto noted = NoteKept(state, check.dependencies.View()); !noted) {
            return noted;
        }
    }

    if (state.cache != nullptr) {
        state.cache->made.materialTextures = static_cast<uint32>(missing.Size());
    }

    return Result<void>::Success();
}

// 굽기가 닿는 텍스처를 모두 모아 간직하지 않은 것을 하나씩 연다.
Result<void> CheckTextures(TexturePass& pass) noexcept {
    ExtractState& state = pass.state;
    for (const MaterialRecord& record : state.materials) {
        if (auto listed = ListTextures(pass, record); !listed) {
            return listed;
        }
    }

    for (const MaterialRecord& record : state.skyMaterials) {
        if (auto listed = ListTextures(pass, record); !listed) {
            return listed;
        }
    }

    if (auto listed = ListTextures(pass, state.cloudMaterial); !listed) {
        return listed;
    }

    Array<uint32> missing(state.allocator);
    if (auto taken = TakeKept(state, missing); !taken) {
        return taken;
    }

    return state.lane.RunEach(ExtractJobKind::CheckMaterialTexture, missing.Size(),
                              [&](ExtractGame& game, usize index) noexcept {
                                  return ReadTexture(state, game,
                                                     state.materialTextureChecks[missing[index]]);
                              });
}

} // namespace

} // namespace extract_material_textures

Result<void> ResolveMaterialTextures(ExtractState& state) noexcept {
    extract_material_textures::TexturePass pass{
        state, HashMap<AssetId, uint32, SeededHash<AssetId>>(state.allocator)};
    if (auto checked = extract_material_textures::CheckTextures(pass); !checked) {
        return checked;
    }

    for (MaterialRecord& record : state.materials) {
        if (auto resolved = extract_material_textures::ResolveRecord(pass, record); !resolved) {
            return resolved;
        }
    }

    // sky 재질의 기록은 값이 있는 표면 조합마다 하나다.
    for (const MaterialRecord& surface : state.materials) {
        if (surface.skyMaterial == NoSkyMaterial) {
            continue;
        }

        if (auto resolved = extract_material_textures::ResolveRecord(
                pass, state.skyMaterials[surface.skyMaterial], &surface);
            !resolved) {
            return resolved;
        }
    }

    // 구름이 없으면 값도 없어 아무 일도 하지 않는다.
    return extract_material_textures::ResolveRecord(pass, state.cloudMaterial);
}

} // namespace rocks::bake_extract
