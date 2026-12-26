#pragma once

#include <AssetCooker/CookProcessor.h>
#include <MaterialCook/MaterialCookProcessor.h>

// 머티리얼 함수(MaterialFunctionBase 파생)의 의존 판정이다(Docs/Design/MaterialSystem 12.8절
// 개정 184). 함수는 EditorOnly라 쿠킹 대상이 아니다. 내용은 부르는 머티리얼에 펼쳐지므로, 대상
// 계산은 함수를 거쳐 그 함수가 읽는 텍스처·컬렉션·profile과 안에서 부르는 함수까지 따라간다.
//
// 사용 예(호스트 — Material 처리기를 등록한 뒤):
//   MaterialFunctionCookProcessor functions(materials);
//   (void)RegisterMaterialFunctionCookProcessor(&functions, table);
namespace rocks {

inline constexpr NuggetProcessorId MaterialFunctionCookProcessorId{
    Guid{0x524f434b4d464e43ull, 0x0000000000000001ull},
    Guid{0x524f434b4d464e56ull, 0x0000000000000001ull}};

class ROCKS_MATERIALCOOK_API MaterialFunctionCookProcessor final : public CookProcessor {
public:
    // materials는 판정하는 Material 처리기다(빌린다 — 처리기보다 오래 산다).
    explicit MaterialFunctionCookProcessor(const MaterialCookProcessor& materials) noexcept
        : materials_(&materials) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return MaterialFunctionCookProcessorId;
    }

    CookDependencyRule
    ClassifyBuildDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                            const AssetIndexEntry& target) const noexcept override {
        return materials_->ClassifyBuildDependency(entry, profile, target);
    }

    // 함수에는 런타임 꼴이 없다. 늘 Unsupported다.
    Result<void> Cook(CookContext& context) const noexcept override;

private:
    const MaterialCookProcessor* materials_;
};

// MaterialFunctionBase에 처리기를 등록한다(state = MaterialFunctionCookProcessor*). 오류: null
// state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_MATERIALCOOK_API Result<void>
RegisterMaterialFunctionCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
