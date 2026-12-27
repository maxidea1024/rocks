#pragma once

#include <AssetCooker/CookProcessor.h>

namespace rocks {

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId TerrainGrassTypeCookProcessorId{
    Guid{0x5465724772617373ull, 0x0000000000000001ull},
    Guid{0x5465724772735665ull, 0x0000000000000001ull}};

// TerrainGrassType 쿠킹 처리기다(Docs/Design/Terrain 6.8.2절 "메시까지 쿠킹하기"). 값은 기본처럼
// 쓴다. variety의 메시와 머티리얼은 Soft 참조라 그대로 두면 프로파일의 cookSoftReferences를 켜야
// 쿠킹되고, 끈 게임에는 풀이 나오지 않는다. 그래서 그래픽 backend가 있는 프로파일에서는 늘 함께
// 쿠킹한다. 전용 서버는 grass를 그리지 않으므로 프로파일의 설정을 따른다.
//
// 사용 예(제품 처리기 묶음):
//   TerrainGrassTypeCookProcessor grassTypes;
//   auto registered = RegisterTerrainGrassTypeCookProcessor(&grassTypes, table);
//
// 상태가 없다. 스레드: 쿠킹 실행기 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainGrassTypeCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return TerrainGrassTypeCookProcessorId;
    }

    // 그래픽 backend가 있는 프로파일의 Soft 의존이면 Follow다.
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;
    Result<void> Cook(CookContext& context) const noexcept override;
};

// state(TerrainGrassTypeCookProcessor*)를 TerrainGrassType 형식에 등록한다(CookProcessorSetup 꼴).
// 오류: state null InvalidArgument, 테이블 등록 오류.
ROCKS_TERRAINTOOLS_API Result<void>
RegisterTerrainGrassTypeCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
