#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshTools/SkeletalMeshNuggetHeader.h>
#include <MeshTools/SkinnedMeshPacking.h>

// 스킨 메시 쿠킹 처리기다(Docs/Design/MeshAnimationAssets 6.7.2절 — MA5b2). SkeletalMesh의 쿠킹
// 패키지를 만든다: 본 계층 검사 → LOD 입력 고르기(생성 LOD·baked 원본) → 너겟 조회(bucket mesh, SCC
// Record) → 미적중이면 원본 로드·빌드(BuildSkinnedMeshLod)·패킹(PackSkinnedMeshLod)·Put →
// 켠 메시면 Polyte(Docs/Design/Polyte 8.4절) → renderData·inverse-bind와 대상 프로파일 값 채우기 →
// 쿠킹 패키지 쓰기(bulk 정렬 4 KiB 하한) → 에디터 객체 되돌리기(성공·실패 모두). 메시가 LOD 설정
// 에셋을 쓰면 그 값을 먼저 메시에 옮기고 끝에 되돌린다(6.9.3절 4). 스켈레톤과 클립은 본을 빼며
// pose를 굽는 LOD가 있을 때만 읽는다(그때만 Build 의존이 있다 — 6.7.2절 3, 6.8.7절).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   SkeletalMeshCookProcessor skinCook;
//   context.cookProcessors = {&RegisterSkeletalMeshCookProcessors, &skinCook};
namespace rocks {

// 스킨 패킹·LOD 입력 규칙의 버전이다(StaticMeshBuildVersion과 같은 역할 — 바뀌면 올린다. 너겟 키에
// 들어간다). 2: 섹션별 연속 정점(Docs/Design/MeshAnimationAssets 6.5절 18).
inline constexpr uint32 SkinnedMeshBuildVersion = 2;

// 쿠킹 패키지 bulk 정렬의 하한이다(LOD 덩어리 시작 4 KiB — 정적 메시와 같다. inverse-bind bulk의
// 16 byte 요구도 이것으로 맞는다). 프로파일 정렬이 더 크면 그것을 쓴다.
inline constexpr uint32 SkeletalMeshStreamingBulkAlignment = 4096;

// 처리기 정체성이다(출력 배치 — 머리·renderData 채우기 — 가 바뀌면 버전 Guid를 바꾼다).
// 2: 쿠킹 천 값과 천 섹션·매핑 stream(Docs/Design/ClothSimulation 8.9절). 3: 섹션 disabled
// (Docs/Design/MeshEditor 5.6절). 4: 섹션 접선 다시 구하기(MeshEditor 8.6절). 5: baked가 있는
// inline 축소 LOD의 생성 판정(Docs/Design/MeshAnimationAssets 6.7.1절 4, 개정 43 — 너겟 키에는
// 고른 원본이 들어 있어 아래 정체성은 그대로다). 6: LOD 축소와 본 빼기(6.8절).
// 7: Polyte(Docs/Design/Polyte 8.4절). 8: 표본 표·영역(Docs/Design/Plume/09-DataPorts/
// 09.21.7-Pu8g4Foundation.ko.md — 패키지 값만, 너겟 값은 그대로). 9: 쓰지 않음(합치기 전의 UV
// 밀도만 든 판). 10: 슬롯의 UV 밀도(Docs/Design/TextureStreaming 5.7.1절)와 8을 합친 것.
inline constexpr NuggetProcessorId SkeletalMeshCookProcessorId{
    Guid{0x524f434b534b4d43ull, 0x0000000000000001ull},
    Guid{0x524f434b534b4d56ull, 0x000000000000000aull}};

// 너겟 키 머리의 정체성이다(너겟 값 — 머리·inverse-bind·LOD byte — 의 뜻이 바뀌면 버전을 올린다).
// 2: 머리 버전 2·LOD 덩어리의 천 매핑 stream. 3: part 2 천 계산 값(LOD 덩어리는 part 3부터 —
// Docs/Design/ClothSimulation 8.10절). 4: 머리 버전 3(섹션 disabled — Docs/Design/MeshEditor
// 5.6절). 5: 머리 버전 4(섹션 접선 다시 구하기 — MeshEditor 8.6절). 6: LOD마다 축소와 본 빼기 항목
// (MeshAnimationAssets 6.8.3절).
inline constexpr NuggetProcessorId SkeletalMeshNuggetProcessorId{
    Guid{0x524f434b534b4d43ull, 0x0000000000000001ull},
    Guid{0x524f434b534b4d4eull, 0x0000000000000006ull}};

// Polyte 너겟 키 머리의 정체성이다(값의 뜻이 바뀌면 버전을 올린다).
inline constexpr NuggetProcessorId SkeletalMeshPolyteNuggetProcessorId{
    Guid{0x524f434b534b504full, 0x0000000000000001ull},
    Guid{0x524f434b534b504eull, 0x0000000000000001ull}};

// 스킨 메시 쿠킹 처리기다(TypeIdOf<SkeletalMesh>()에 등록). 한 스레드에서 쓴다(쿠킹 실행기와 같다).
// Cook 오류: SkeletalMesh가 아님 TypeMismatch, 원본 LOD 수가 SkeletalMeshMaxLods를 넘음
// InvalidSetting(InvalidArgument), 본 계층 위반 InvalidSkeletonData(detail = 본 —
// ValidateBoneHierarchy의 오류), 굽는 pose를 읽지 못함(ReadSkeletalMeshBakePoses의 오류), 쓸 LOD가
// 없음 InvalidSource(InvalidArgument), 원본 로드 실패 InvalidSource(그 오류), 빌드 실패는 그 진단
// 코드와 오류(detail = 쿠킹 LOD), 패킹 실패(진단 None, detail = 쿠킹 LOD — 크기 넘침
// CapacityExceeded), 너겟 머리 상한(프로필·morph 65535개, 본 목록 MeshMaxBones) 초과
// InvalidSetting(InvalidArgument), 천(Docs/Design/ClothSimulation 8.9절 — 켠 weight map 값 수 오류
// InvalidSetting(detail = 천), 바인딩 섹션이 범위 밖·삼각형 0 InvalidSetting(detail = 쿠킹 LOD),
// 영향 다섯 매핑의 퇴화 원천 삼각형 InvalidSetting(detail = 천), 천 원본 위반
// InvalidSource(이름·공유 설정은 detail = 천, 원본 바인딩은 detail = 원본 LOD), 쿠킹 결과가 로드
// 검증을 못 넘음 진단 None, 객체 천 칸을 되돌리지 못함 진단 None — Error 로그, 객체에 쿠킹 천 값이
// 남는다), verify 불일치 NuggetMismatch(InvalidArgument), required 너겟 캐시 실패(진단 None — 원인
// 오류), Registry Name pool·bulk 원본 없음 InvalidArgument(진단 None), 이름 pool 오류, 쓰기 오류,
// 할당 실패 OutOfMemory.
class ROCKS_MESHTOOLS_API SkeletalMeshCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return SkeletalMeshCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 너겟 키에 넣는 빌드 규칙의 버전들을 적는다. 버전만 올려도 패키지를 다시 쿠킹한다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    // 빌드한 LOD 수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 Builds() const noexcept {
        return builds_;
    }

    // Polyte를 만든 횟수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 PolyteBuilds() const noexcept {
        return polyteBuilds_;
    }

    // 마지막 Cook이 만든 SCC key다(시험 — 너겟 캐시가 없었으면 앞 값 그대로).
    const ContentHash& LastNuggetKey() const noexcept {
        return lastKey_;
    }

private:
    // 메시 asset 하나를 쿠킹한다. LOD 설정 에셋의 값은 이미 메시에 있다.
    Result<void> CookMesh(CookContext& context, ObjectHandle asset) const noexcept;

    mutable uint64 builds_ = 0;
    mutable uint64 polyteBuilds_ = 0;
    mutable ContentHash lastKey_{};
};

// 쿠킹 처리기 등록이다(AssetCookProcessorSetup — state = SkeletalMeshCookProcessor*, 명령 동안
// 산다). 오류: null state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_MESHTOOLS_API Result<void>
RegisterSkeletalMeshCookProcessors(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
