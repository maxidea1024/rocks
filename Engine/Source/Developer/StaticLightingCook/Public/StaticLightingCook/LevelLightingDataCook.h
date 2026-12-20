#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>

// LevelLightingData 쿠킹 처리기다(Docs/Design/Ignis 14.6.9절 IG1c2 — UE LightMap.cpp:3072–3101가
// 플랫폼 기능 HighQualityLightmaps·LowQualityLightmaps가 없으면 텍스처 참조를 null로 직렬화하는
// 것과 같다).
// - 판정: Hard 간선의 의존이 꺼진 역할(TargetProfile highQualityLightmaps·lowQualityLightmaps)의
//   태그(LightingDataTags.h)에만 있으면 Skip이다. 켜진 역할(그림자 포함)의 태그에도 있으면
//   Default다(남긴다).
// - Cook: Validate를 먼저 부르고(어기면 CorruptPackage), 꺼진 역할의 atlas 칸을 null로 바꿔 기본
//   쓰기를 한 뒤 성공·실패 모두 에디터 값을 되돌린다.
// - 색인 태그와 자료 대조: 남기는 텍스처를 판정이 Skip이라 하면 쓰지 않고 MissingDependency(related
//   = 그 텍스처, error NotFound)로 실패한다. null로 쓰는 텍스처의 판정이 Default면(태그가 없어
//   대상이 됨) 쓰고 경고 StaleIndexTags(related = 그 텍스처)를 context.warnings에 낸다.
// - 깊이 맵·볼륨 층 bulk는 쿠킹 패키지 안이다(기본 배치). EditorOnly 칸은 writer가 뺀다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   LevelLightingDataCookProcessor lighting;
//   if (auto registered = RegisterLevelLightingDataCookProcessor(&lighting, table); !registered) {
//       return registered;
//   }
//
// 스레드: Cook은 쿠킹 실행기 스레드(Registry 소유 스레드)다. ClassifyCookDependency는 상태가 없어
// 여러 스레드가 동시에 불러도 된다(에디터 소스 Thread 방식).
namespace rocks {

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId LevelLightingDataCookProcessorId{
    Guid{0x524f434b4c424443ull, 0x0000000000000001ull},
    Guid{0x524f434b4c424456ull, 0x0000000000000001ull}};

// GeneratedType<LevelLightingData>에 등록한다. Cook 오류(진단은 context.failure): 문맥 칸
// (allocator·registry·entry·profile) 없음 InvalidArgument, LevelLightingData가 아님 TypeMismatch,
// Validate 위반 CorruptPackage(error CorruptData), 남기는 텍스처를 판정이 Skip함
// MissingDependency(error NotFound), 경고 넣기 OutOfMemory, Registry 오류, 쓰기 오류, 되돌리기
// 오류(Error 로그 — 열린 에디터 패키지는 저장하지 않고 닫아야 한다).
class ROCKS_STATICLIGHTINGCOOK_API LevelLightingDataCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return LevelLightingDataCookProcessorId;
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 레벨 조명 자료는 언어별 에셋 판을 가질 수 없다(Docs/Design/Localization 6.5절 LZ5d2c — 레벨이
    // 태그로 붙잡고 내용이 레벨 배치에 묶인다).
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }
};

// 쿠킹 처리기 등록이다(state = LevelLightingDataCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_STATICLIGHTINGCOOK_API Result<void>
RegisterLevelLightingDataCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
