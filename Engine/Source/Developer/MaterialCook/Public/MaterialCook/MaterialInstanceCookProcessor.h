#pragma once

#include <AssetCooker/CookProcessor.h>

// MaterialInstance 쿠킹 처리기다(Docs/Design/MaterialSystem 12.8절 MS3d3 "static 변형"). static
// 변형(static 값·기본 속성·레이어 override)은 MS6이 번역하므로, 그때까지 그런 인스턴스는 기본
// 처리기처럼 쓰되 MaterialStaticVariantPending 경고(related = 부모)를 남긴다 — 실행 시에는 부모
// artifact를 쓴다(조용히 대체하지 않는다).
//
// 사용 예(호스트):
//   MaterialInstanceCookProcessor instances;
//   (void)RegisterMaterialInstanceCookProcessor(&instances, table);
namespace rocks {

inline constexpr NuggetProcessorId MaterialInstanceCookProcessorId{
    Guid{0x524f434b4d494e43ull, 0x0000000000000001ull},
    Guid{0x524f434b4d494e56ull, 0x0000000000000001ull}};

class ROCKS_MATERIALCOOK_API MaterialInstanceCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return MaterialInstanceCookProcessorId;
    }

    // 오류: 대표 에셋이 MaterialInstance가 아님 TypeMismatch, 기본 쓰기의 오류, 할당 실패.
    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(state = MaterialInstanceCookProcessor*). 오류: null state InvalidArgument,
// CookProcessorTable::Register의 오류.
ROCKS_MATERIALCOOK_API Result<void>
RegisterMaterialInstanceCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
