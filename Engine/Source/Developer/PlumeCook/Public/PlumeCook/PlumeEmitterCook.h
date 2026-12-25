#pragma once

#include <AssetCooker/CookProcessor.h>

// PlumeEmitter 쿠킹 처리기다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.4절 —
// UE UNiagaraSpriteRendererProperties::CacheDerivedData·Serialize의 쿠킹 직렬화). 이미터의 모든
// 버전에서 cutoutTexture가 있는 Sprite 렌더러마다 cutout을 구워(BakePlumeCutout) 쿠킹 패키지의
// cutoutVertices에 싣는다(쿠킹 값은 지역에 만든 뒤 교환·쓰기·교환 — 편집 객체는 빈 채로 돌아간다).
// Mesh 렌더러 원소의 lodLevel·lodBias는 binding 기본값으로 바꿔 쓰고 되돌린다(10.17-Pu7dMeshPrep
// 10.17.2절 — 시스템 밖이라 static 변수 기록이 없다).
// 결과는 너겟 bucket plume에 둔다(context.nuggets가 있을 때).
//
// 진단: 대표 에셋이 이미터가 아님 TypeMismatch, 텍스처 패키지를 열 수 없음·텍스처가 아님
// MissingDependency(related = 텍스처 패키지 id), verify 불일치 NuggetMismatch, required 너겟 실패는
// 그 오류, SubUV 수 규칙 위반·원본 slice·layer가 1이 아님 InvalidArgument, 원본 bulk 크기 불일치
// InvalidSource(CorruptData), 받지 않는 원본 형식은 처리기 경고 PlumeCutoutUnsupportedFormat, 볼록
// 껍질을 못 만든 프레임은 처리기 경고 PlumeCutoutDegenerateHull(둘 다 related = 텍스처 패키지 id —
// 그 프레임은 기본 사각형으로 굽는다).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   PlumeEmitterCookProcessor emitterCook;
//   context.cookProcessors = {&RegisterPlumeEmitterCookProcessor, &emitterCook};
//
// 수명: 처리기는 상태가 없다. 스레드: 쿠킹 실행기 스레드(Registry 소유 스레드) 전용이다.
namespace rocks {

// 처리기 정체성이다(버전 1: PU6b 첫 판). 출력 배치가 바뀌면 버전을 올린다(굽기 결과 배치는 설정
// 키의 PlumeCutoutBakeVersion이 담는다).
inline constexpr NuggetProcessorId PlumeEmitterCookProcessorId{
    Guid{0x524f434b504c454dull, 0x0000000000000001ull},
    Guid{0x524f434b504c4556ull, 0x0000000000000001ull}};

class ROCKS_PLUMECOOK_API PlumeEmitterCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return PlumeEmitterCookProcessorId;
    }

    // 굽기 버전(PlumeCutoutBakeVersion)과 LOD 값 채우기 버전(PlumeMeshLodCacheVersion)을 쓴다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(state = PlumeEmitterCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_PLUMECOOK_API Result<void>
RegisterPlumeEmitterCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
