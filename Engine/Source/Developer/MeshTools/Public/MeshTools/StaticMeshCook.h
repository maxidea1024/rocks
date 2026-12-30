#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshNuggetHeader.h>
#include <MeshTools/StaticMeshPacking.h>
#include <MeshTools/StaticMeshScreenSizes.h>
#include <Physics/PhysicsSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

// 정적 메시 쿠킹 처리기다(Docs/Design/MeshAnimationAssets 5.5.2절 — MA2b2). StaticMesh의 쿠킹
// 패키지를 만든다: LOD 입력 고르기(생성 LOD·baked 원본·축소) → 너겟 조회(bucket mesh, SCC Record) →
// 미적중이면 원본 로드·빌드(BuildStaticMeshLod)·축소(ReduceStaticMeshLod)·정점 순서
// (OptimizeStaticMeshOrder)·패킹(PackStaticMeshLod)·물리 쿠킹 형상(convex·충돌
// LOD 삼각형 — PhysicsModule 7.1.30절 PH6e3b)·Put → 거리장(bucket meshfield, 프로파일이나 메시가 켤
// 때 — Docs/Design/Renderer 37.5a절)과 카드(bucket meshcards — 37.5e절), Polyte(bucket polyte,
// 프로파일과 메시가 켤 때 — Docs/Design/Polyte 3.6절. LOD 0은 대체 메시가 된다) → renderData·
// cookedCollision·distanceField·cards·polyte와 대상 프로파일 값 채우기 → 기본 처리기처럼 쿠킹
// 패키지 쓰기(bulk 정렬 4 KiB 하한) → 에디터 객체 되돌리기(성공·실패 모두). 쿠킹하지 못한 물리
// 형상(실행 중과 같은 거부)은 경고(InvalidSource — setting은 convex 번호, 삼각형은
// StaticMeshCookedTriangleWarningSetting)와 빈 ref이고, 무효 convex transform은 InvalidSetting
// 경고(setting = convex 번호 — 단위 transform으로 굽는다)다. complexCollisionMesh가 다른 패키지
// 메시면 그 메시 충돌 LOD의 삼각형을 굽는다(PhysicsModule 7.1.30절 PH6e5a — 열 수 없으면
// MissingDependency).
//
// 물리 쿠킹 형상은 SetPhysicsSettings로 받은 프로젝트 물리 설정(margin)으로 굽는다(PhysicsModule
// 7.1.30절 PH6e3c — 받지 않으면 코드 기본값).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   StaticMeshCookProcessor meshCook;
//   if (auto set = meshCook.SetPhysicsSettings(projectPhysics); !set) { return set; }
//   context.cookProcessors = {&RegisterStaticMeshCookProcessors, &meshCook};
namespace rocks {

// 쿠킹하지 못한 충돌 삼각형 경고의 setting 값이다(convex 경고는 convex 번호 —
// PhysicsModule 7.1.30절 PH6e3b).
inline constexpr uint32 StaticMeshCookedTriangleWarningSetting = NumericLimits<uint32>::Max();

// 메시의 LOD 그룹 이름이 대상 프로파일에 없다는 경고(UnsupportedSetting)의 setting 값이다. 그룹의
// 보정 없이 쿠킹한다(뺀 LOD의 경고는 LOD 번호 — Docs/Design/MeshAnimationAssets 5.8.2절).
inline constexpr uint32 StaticMeshUnknownLodGroupWarningSetting = NumericLimits<uint32>::Max();

// 거리장 대체 메시에 원래 메시에 없는 번호의 섹션이 있어 뺐다는 경고(InvalidSetting)의 setting
// 값이다(Docs/Design/Renderer 37.5a절).
inline constexpr uint32 StaticMeshDistanceFieldSectionWarningSetting =
    NumericLimits<uint32>::Max() - 1;

// 패킹·LOD 입력 규칙의 버전이다(텍스처 TextureBuildVersion과 같은 역할 — 바뀌면 올린다. 너겟 키에
// 들어간다). 2: LOD 축소와 정점 순서(Docs/Design/MeshAnimationAssets 5.7절). 3: 삼각형 묶음
// (Docs/Design/Renderer 36.7.2절).
inline constexpr uint32 StaticMeshBuildVersion = 3;

// 쿠킹 패키지 bulk 정렬의 하한이다(LOD 덩어리 시작 4 KiB — 텍스처 스트리밍 덩어리와 같은 렌더 요구,
// TextureStreaming 4.9절). 프로파일 정렬이 더 크면 그것을 쓴다.
inline constexpr uint32 StaticMeshStreamingBulkAlignment = 4096;

// 처리기 정체성이다(출력 배치 — 머리·renderData 채우기 — 가 바뀌면 버전 Guid를 바꾼다). 5: 섹션
// disabled(Docs/Design/MeshEditor 5.6절). 6: 섹션 접선 다시 구하기(MeshEditor 8.6절). 7: 거리장
// (Docs/Design/Renderer 37.5a절). 8: 카드(37.5e절). 9: LOD 축소·정점 순서·축소 오차로 정한 화면
// 크기(Docs/Design/MeshAnimationAssets 5.7절). 10: Polyte(Docs/Design/Polyte 3.6절). 11: LOD마다
// 읽을 라이트맵의 LOD 번호(Renderer 30.6.11절). 12: 삼각형 묶음(Docs/Design/Renderer 36.7.2절).
// 13: Polyte의 본 수(Docs/Design/Polyte 8.4절). 14: 충돌 삼각형의 UV(Docs/Design/PhysicsModule
// 14.6절). 15: 면적 가중 표본 표(Docs/Design/Plume 9.20.8절). 16: 슬롯의 UV 밀도
// (Docs/Design/TextureStreaming 5.7.1절).
inline constexpr NuggetProcessorId StaticMeshCookProcessorId{
    Guid{0x524f434b4d455343ull, 0x0000000000000001ull},
    Guid{0x524f434b4d455356ull, 0x0000000000000010ull}};

// 너겟 키 머리의 정체성이다(너겟 값 — 머리·LOD byte — 의 뜻이 바뀌면 버전을 올린다). 5: 머리
// 버전 5(섹션 disabled — Docs/Design/MeshEditor 5.6절). 6: 머리 버전 6(섹션 접선 다시 구하기 —
// MeshEditor 8.6절). 7: 머리 버전 7(축소 오차 — Docs/Design/MeshAnimationAssets 5.7절). 8: 머리
// 버전 8(삼각형 묶음 — Docs/Design/Renderer 36.7.2절). 9: 머리 버전 9(충돌 삼각형의 UV —
// Docs/Design/PhysicsModule 14.6절).
inline constexpr NuggetProcessorId StaticMeshNuggetProcessorId{
    Guid{0x524f434b4d455343ull, 0x0000000000000001ull},
    Guid{0x524f434b4d45534eull, 0x0000000000000009ull}};

// 거리장 너겟 키 머리의 정체성이다(값의 뜻이 바뀌면 버전을 올린다).
inline constexpr NuggetProcessorId StaticMeshDistanceFieldNuggetProcessorId{
    Guid{0x524f434b4d534446ull, 0x0000000000000001ull},
    Guid{0x524f434b4d53444eull, 0x0000000000000001ull}};

// 카드 너겟 키 머리의 정체성이다(값의 뜻이 바뀌면 버전을 올린다).
inline constexpr NuggetProcessorId StaticMeshCardsNuggetProcessorId{
    Guid{0x524f434b4d534344ull, 0x0000000000000001ull},
    Guid{0x524f434b4d53434eull, 0x0000000000000001ull}};

// Polyte 너겟 키 머리의 정체성이다(값의 뜻이 바뀌면 버전을 올린다).
inline constexpr NuggetProcessorId StaticMeshPolyteNuggetProcessorId{
    Guid{0x524f434b4d53504full, 0x0000000000000001ull},
    Guid{0x524f434b4d53504eull, 0x0000000000000001ull}};

// 대상 프로파일의 쿠킹 정점 색 형식이다(graphicsBackends에 OpenGL이 있으면 UByte4Unorm — 5.5.2절
// 2).
//
// 사용 예:
//   const MeshColorFormat color = StaticMeshColorFormat(*context.profile);
ROCKS_MESHTOOLS_API MeshColorFormat StaticMeshColorFormat(const TargetProfile& profile) noexcept;

// 대상 프로파일이 장치를 갖는지다(graphicsBackends가 비면 전용 서버 — renderData의 stream을 비운다,
// 5.5.2절 3).
//
// 사용 예:
//   if (!StaticMeshProfileHasDevice(profile)) { /* 서버 쿠킹 */ }
ROCKS_MESHTOOLS_API bool StaticMeshProfileHasDevice(const TargetProfile& profile) noexcept;

// 정적 메시 쿠킹 처리기다(TypeIdOf<StaticMesh>()에 등록). 한 스레드에서 쓴다(쿠킹 실행기와 같다).
// Cook 오류: StaticMesh가 아님 TypeMismatch, 원본 LOD 수가 StaticMeshMaxLods를 넘음 InvalidSetting
// (InvalidArgument), 쓸 LOD가 없음 InvalidSource(InvalidArgument), 원본 로드 실패 InvalidSource(그
// 오류), 빌드 실패는 그 진단 코드와 오류, verify 불일치 NuggetMismatch(InvalidArgument), required
// 너겟 캐시 실패(진단 None — 원인 오류), Registry Name pool·bulk 원본 없음 InvalidArgument(진단
// None), 속성 이름 pool 오류, 쓰기 오류, 할당 실패 OutOfMemory.
class ROCKS_MESHTOOLS_API StaticMeshCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return StaticMeshCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 쿠킹 형상 형식(물리 라이브러리 판·commit·patch·schema·축·단위와 margin 비율·상한 — UE
    // GetGeometryDDCKey와 같이)을 패키지 cookKey에 넣는다(PhysicsModule 7.1.30절 PH6e3c·9.9.3절 —
    // 프로젝트가 margin을 바꾸거나 물리 라이브러리 형식이 바뀌면 메시 패키지를 다시 굽는다).
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    // 물리 쿠킹 형상(convex hull·삼각형 메시)과 그 형식·너겟 키가 쓰는 프로젝트 물리 설정을
    // 둔다(PhysicsModule 7.1.30절 PH6e3c — 실행 중 장면이 쓰는 PhysicsSettings와 같아야 쿠킹 hull이
    // 맞는다). 쿠킹 전에 부른다(cookKey가 이 값을 읽는다). 오류: PhysicsSettings::Validate
    // 거부(InvalidArgument — 값은 그대로).
    //
    // 사용 예:
    //   PhysicsSettings physics;
    //   physics.collisionMarginFraction = 0.08f;
    //   if (auto set = meshCook.SetPhysicsSettings(physics); !set) { /* 설정 오류 */ }
    Result<void> SetPhysicsSettings(const PhysicsSettings& settings) noexcept;

    // 쿠킹이 쓰는 물리 설정이다(SetPhysicsSettings 값, 없으면 코드 기본값).
    const PhysicsSettings& GetPhysicsSettings() const noexcept {
        return physics_;
    }

    // 빌드한 LOD 수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 Builds() const noexcept {
        return builds_;
    }

    // 만든 거리장 수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 DistanceFieldBuilds() const noexcept {
        return distanceFieldBuilds_;
    }

    // 카드를 만든 횟수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 CardBuilds() const noexcept {
        return cardBuilds_;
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
    PhysicsSettings physics_{};
    mutable uint64 builds_ = 0;
    mutable uint64 distanceFieldBuilds_ = 0;
    mutable uint64 cardBuilds_ = 0;
    mutable uint64 polyteBuilds_ = 0;
    mutable ContentHash lastKey_{};
};

// 설정 문맥(호스트 HostSettings — asset-cook이 쿠킹 프로젝트 층을 넣은 뒤)의 PhysicsSettings를
// processor에 넘긴다(PhysicsModule 7.1.30절 PH6e3c — 제품 쿠킹 등록이 부른다). 설정 없이 기본값으로
// 굽지 않는다: 오류(Error 로그): settings가 null(호스트 설정 부팅 실패 — InvalidArgument),
// PhysicsSettings가 등록되지 않음(Physics 모듈이 호스트 모듈 집합에 없음 — NotFound),
// SetPhysicsSettings 거부(InvalidArgument). 실패하면 processor 값은 그대로다.
//
// 사용 예:
//   if (auto set = ConfigureStaticMeshCookPhysics(meshCook, settings); !set) { return set; }
ROCKS_MESHTOOLS_API Result<void>
ConfigureStaticMeshCookPhysics(StaticMeshCookProcessor& processor,
                               const config::ConfigContext* settings) noexcept;

// 쿠킹 처리기 등록이다(AssetCookProcessorSetup — state = StaticMeshCookProcessor*, 명령 동안 산다).
// 오류: null state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_MESHTOOLS_API Result<void>
RegisterStaticMeshCookProcessors(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
