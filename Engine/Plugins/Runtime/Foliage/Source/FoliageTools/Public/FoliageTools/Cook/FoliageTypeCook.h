#pragma once

#include <AssetCooker/CookProcessor.h>

namespace rocks {

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId FoliageTypeCookProcessorId{
    Guid{0x466f6c6961676554ull, 0x0000000000000001ull},
    Guid{0x466f6c6961676556ull, 0x0000000000000001ull}};

// 식생 타입(FoliageType의 모든 파생)의 쿠킹 처리기다(Docs/Design/Foliage 8.3절). 값은 기본처럼
// 쓴다. 가상 텍스처와 물리 재질은 Soft 참조라 그대로 두면 프로파일의 cookSoftReferences를 켜야
// 쿠킹된다. 물리 재질은 전용 서버에도 필요하므로 어느 프로파일에서나 함께 쿠킹한다.
//
// 사용 예:
//   FoliageTypeCookProcessor types;
//   auto registered = table.Register(GeneratedType<FoliageType>::Id(), types);
//
// 상태가 없다. 스레드: 쿠킹 실행기 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageTypeCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return FoliageTypeCookProcessorId;
    }

    // Soft 의존이면 Follow다.
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;
    Result<void> Cook(CookContext& context) const noexcept override;
};

} // namespace rocks
