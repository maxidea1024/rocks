#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <MaterialCompiler/MaterialLayerOverride.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCompiler/MaterialTranslationInput.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialStaticVariantInputs.h>
#include <MaterialCook/MaterialTranslationLinkInputs.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

// 쿠킹 밖에서 머티리얼을 번역하는 입력 조립이다(Docs/Design/MaterialSystem 12.10절 끝 개정 149,
// Docs/Design/Ignis 14.9.1절). 대표 에셋(Material 또는 MaterialInstance)에서 루트 Material·static
// 변형 유효 입력을 풀고, 루트를 읽기 borrow로 쥔 채 쿠킹과 같은 함수로 번역 입력을 모은다(그래프
// 참조 닫힘·참조 표·변형 static 값 거르기). 대상(형식 사실·품질·lightBake)은 부르는 쪽이
// 정한다. 조명 굽기(Ignis)가 lightBake 대상 번역에 쓴다.
//
// 사용 예:
//   MaterialTranslationPrepared prepared(allocator);
//   if (auto done = prepared.Prepare(gather, catalog, asset); !done) { ... }
//   material::MaterialTranslation translation(allocator);
//   auto input = prepared.Input(catalog, names, nullptr, target);
//   material::TranslateMaterial(allocator, input, translation);
//
// 수명: Prepare 뒤 이 객체가 루트 Material 읽기 borrow를 쥔다(활성 borrow는 전체 GC를 막는다 —
// 번역이 끝나면 버린다). Input의 참조는 이 객체와 catalog·names보다 오래 쓰지 않는다. 스레드:
// Registry 소유 스레드 전용이다.
namespace rocks {

class Material;
class MaterialCookCatalog;

class ROCKS_MATERIALCOOK_API MaterialTranslationPrepared {
public:
    explicit MaterialTranslationPrepared(Allocator& allocator) noexcept;
    ~MaterialTranslationPrepared();

    MaterialTranslationPrepared(const MaterialTranslationPrepared&) = delete;
    MaterialTranslationPrepared& operator=(const MaterialTranslationPrepared&) = delete;

    // asset의 번역 입력을 모은다(앞서 모은 것을 비운다). Material이면 자기 그래프·traits,
    // 인스턴스면 ResolveMaterialStaticVariantInputs의 루트·유효 traits·static 값·레이어
    // 스택이다(변형 판정과 무관 — 변형이 아닌 인스턴스도 사슬을 합친 같은 입력이라 가장 가까운 변형
    // 조상과 같은 번역이다).
    // 오류: context의 registry· opener가 null이거나 asset이 null이면 InvalidArgument,
    // Material·MaterialInstance가 아니면 TypeMismatch, 사슬 해석 오류(부모 없음 NotFound 등),
    // 모으기 오류, 할당 실패. 에디터 데이터 없는 빌드에서는 Unsupported다.
    Result<void> Prepare(const MaterialCookGatherContext& context,
                         const MaterialCookCatalog& catalog, ObjectHandle asset) noexcept;

    // 루트 Material이다(Prepare 성공 뒤에만 — 그 전에는 null).
    const Material* Root() const noexcept {
        return root_;
    }

    // 루트 Material의 객체다(Prepare 성공 뒤에만 — 그 전에는 null).
    ObjectHandle RootObject() const noexcept {
        return rootObject_;
    }

    AssetId RootId() const noexcept {
        return rootId_;
    }

    // 대표 에셋이 MaterialInstance인가.
    bool IsInstance() const noexcept {
        return instance_;
    }

    // 번역 traits다(인스턴스면 유효 traits).
    const material::MaterialTraitsDesc& Traits() const noexcept;

    // 번역 static 값이다(인스턴스면 루트 기본값과 다른 것만, Material이면 빈다).
    Span<const material::MaterialStaticParameterValue> Statics() const noexcept {
        return statics_.View();
    }

    // 유효 레이어 스택이다(루트 기본 목록과 다를 때만 — 아니면 빈다).
    Span<const material::MaterialLayerOverride> Layers() const noexcept;

    bool OverridesLayers() const noexcept {
        return instance_ && variant_.overridesLayers;
    }

    // 유효 칠 layer weight다(인스턴스만 — Docs/Design/Terrain 14.6.2절).
    Span<const material::MaterialStaticLayerWeight> LayerWeights() const noexcept;

    const MaterialCookSources& Sources() const noexcept {
        return sources_;
    }

    // 번역이 쓰는 참조의 번호 공간이다(CollectMaterialReferenceTables — 저장된 필드가 뒤처져도
    // 쿠킹과 같은 번호다).
    const MaterialReferenceTables& References() const noexcept {
        return references_.all;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 번역 입력이다(쿠킹 처리기와 같은 칸 — 12.8절 MS3d3 4단계). Prepare 성공 뒤에만 부른다(루트
    // 그래프는 에디터 데이터다).
    material::MaterialTranslationInput
    Input(const MaterialCookCatalog& catalog, NamePool& names,
          const material::MaterialAttributeTable* attributes,
          const material::MaterialTranslationTarget& target) const noexcept;

    // 위와 같되 traits로 번역한다(노드 미리보기 — BuildMaterialNodePreview). traits는 번역이 끝날
    // 때까지 살아 있어야 한다.
    material::MaterialTranslationInput
    InputWithTraits(const material::MaterialTraitsDesc& traits, const MaterialCookCatalog& catalog,
                    NamePool& names, const material::MaterialAttributeTable* attributes,
                    const material::MaterialTranslationTarget& target) const noexcept;

    // 이 입력·target의 번역 너겟 키다(ComputeMaterialTranslationKey — 같은 키면 같은 번역이다,
    // Ignis 14.9.1절 variantHash). 오류: ComputeMaterialTranslationKey와 같다, Prepare 전이면
    // InvalidArgument.
    Result<ContentHash> TranslationKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       const MaterialCookCatalog& catalog,
                                       const material::MaterialAttributeTable* attributes,
                                       const material::MaterialTranslationTarget& target,
                                       Guid projectGeneration) const noexcept;

    // 이 번역의 파라미터 표·연결 입력이다(MaterialTranslationLinker — Ignis 결정 IGD55).
    // 참조 번호는 References()를 따르고, asset은 Log에 적을 대표 에셋 id다. Prepare 성공 뒤에만
    // 부르고, 결과는 이 객체의 다음 Prepare 전까지만 쓴다(루트 그래프와 표를 빌린다).
    MaterialTranslationLinkInputs LinkInputs(const MaterialCookCatalog& catalog,
                                             AssetId asset) const noexcept;
#endif

private:
    void Clear() noexcept;

    Allocator* allocator_;
    MaterialStaticVariantInputs variant_;
    bool instance_ = false;
    Borrow<Material> borrow_;
    const Material* root_ = nullptr;
    ObjectHandle rootObject_{};
    AssetId rootId_{};
    MaterialCookSources sources_;
    Array<material::MaterialStaticParameterValue> statics_;
    MaterialCookReferenceTables references_;
};

} // namespace rocks
