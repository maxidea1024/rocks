#pragma once

#include <AssetCooker/CookProcessor.h>
#include <MaterialCook/MaterialCookProcessor.h>

// MaterialInstance 쿠킹 처리기다(Docs/Design/MaterialSystem 12.9절 MS6b 8항). Material 처리기를
// 빌려 static 변형이면 자기 셰이더 집합(staticPermutation·셰이더 묶음 Record)을 쿠킹하고, 아니면
// override 배열을 그대로 쓰고 빈 Record를 둔다(MaterialCookProcessor::CookInstance). 레이어 스택
// override는 유효 레이어 스택으로 번역한다(12.10절 MS7a).
//
// 사용 예(호스트):
//   MaterialCookProcessor materials(allocator, formats, nullptr);
//   MaterialInstanceCookProcessor instances(materials);
//   (void)RegisterMaterialInstanceCookProcessor(&instances, table);
namespace rocks {

inline constexpr NuggetProcessorId MaterialInstanceCookProcessorId{
    Guid{0x524f434b4d494e43ull, 0x0000000000000001ull},
    Guid{0x524f434b4d494e56ull, 0x0000000000000006ull}};

class ROCKS_MATERIALCOOK_API MaterialInstanceCookProcessor final : public CookProcessor {
public:
    // materials는 형식 사실·셰이더 묶음 테이블을 쥔 Material 처리기다(빌린다 — 처리기보다 오래
    // 산다).
    explicit MaterialInstanceCookProcessor(const MaterialCookProcessor& materials) noexcept
        : materials_(&materials) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return MaterialInstanceCookProcessorId;
    }

    // 노드는 Material 처리기가 고정한다.
    Result<void> BeginPass() const noexcept override {
        return materials_->BeginPass();
    }

    void EndPass() const noexcept override {
        materials_->EndPass();
    }

    // 변형 번역이 읽는 설정이라 Material 처리기와 같다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override {
        materials_->WriteSettingsKey(writer, entry);
    }

    // 인스턴스 자기 아래의 사용 대상 유도다(Material 처리기와 같은 함수 — 12.9절 MS6b 3항).
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override {
        return materials_->WriteDerivedKey(writer, entry, index);
    }

    // Polyte 대체 머티리얼의 판정이다(Material 처리기와 같다).
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override {
        return materials_->ClassifyCookDependency(entry, profile, dependency);
    }

    // 레이어 함수와 부모의 판정이다(Material 처리기와 같다).
    CookDependencyRule
    ClassifyBuildDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                            const AssetIndexEntry& target) const noexcept override {
        return materials_->ClassifyBuildDependency(entry, profile, target);
    }

    // 오류: MaterialCookProcessor::CookInstance와 같다.
    Result<void> Cook(CookContext& context) const noexcept override {
        return materials_->CookInstance(context);
    }

private:
    const MaterialCookProcessor* materials_;
};

// 쿠킹 처리기 등록이다(state = MaterialInstanceCookProcessor*). 오류: null state InvalidArgument,
// CookProcessorTable::Register의 오류.
ROCKS_MATERIALCOOK_API Result<void>
RegisterMaterialInstanceCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
