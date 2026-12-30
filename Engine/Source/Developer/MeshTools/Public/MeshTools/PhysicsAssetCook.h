#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Physics/PhysicsSettings.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// physics asset 쿠킹 처리기다(Docs/Design/PhysicsModule 9.9.3절 PH9e4 — UE body setup마다
// CookedFormatData). body 순 → body 안 convex 순으로 convex 점을 원본 bulk에서 읽어 구워
// (BakeConvexPoints — 실행 중 로드와 같은 함수) 물리 쿠킹 API로 hull을 굽고, 패키지 안 bulk로 실어
// PhysicsAsset::cookedFormat·PhysicsAssetBody::cookedConvexes를 채워 기본 쓰기로 쓴 뒤 에디터
// 객체를 되돌린다(성공·실패 모두). 장치 없는 프로파일(전용 서버)도 굽는다.
//
// 경고(쿠킹은 계속): hull 거부(실행 중과 같은 거부)는 InvalidSource와 빈 ref, 무효 convex
// transform은 InvalidSetting(단위 transform으로 굽는다). 경고 setting·실패 detail은
// PhysicsAssetCookSetting(body, convex)다.
//
// 물리 쿠킹 형상은 SetPhysicsSettings로 받은 프로젝트 물리 설정(margin)으로 굽는다(받지 않으면 코드
// 기본값 — 시험·설정 없는 호스트).
//
// 너겟 캐시(9.9.3절 PH9e4b — UE DDC): context.nuggets가 있으면 bucket physics에서 hull을 찾는다.
// 지역 키는 쿠킹 형식과 convex 입력(점·index bulk 정체성, transform)만이라 body 경계·다른 형상만
// 바뀌면 적중이다. 적중이면 점을 읽거나 굽지 않고(경고는 같다), 손상 적중은 Reject 뒤 굽고,
// verifyNuggets면 다시 구워 대조한다(다르면 NuggetMismatch). 미적중이면 쓰기 뒤 Put한다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   PhysicsAssetCookProcessor physicsCook;
//   if (auto set = ConfigurePhysicsAssetCookPhysics(physicsCook, settings); !set) { return set; }
//   (void)RegisterPhysicsAssetCookProcessor(&physicsCook, table);
namespace rocks {

// 진단 setting·detail의 body 번호 자리(위 16 bit)다.
inline constexpr uint32 PhysicsAssetCookBodyShift = 16;
// body 안 convex 번호의 최댓값이다(16 bit — 넘는 번호는 이 값으로 포화).
inline constexpr uint32 PhysicsAssetCookConvexMask = 0xFFFFu;

// 진단의 convex 위치다: (body 번호 << 16) | body 안 convex 번호(16 bit로 포화). body는
// PhysicsAssetMaxBodies(4096) 아래라 12 bit에 든다.
//
// 사용 예:
//   CHECK(warning.setting == PhysicsAssetCookSetting(2, 1));
constexpr uint32 PhysicsAssetCookSetting(usize body, usize convex) noexcept {
    const uint32 clamped = convex > PhysicsAssetCookConvexMask ? PhysicsAssetCookConvexMask
                                                               : static_cast<uint32>(convex);
    return (static_cast<uint32>(body) << PhysicsAssetCookBodyShift) | clamped;
}

// 처리기 정체성이다(출력 배치가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId PhysicsAssetCookProcessorId{
    Guid{0x524f434b50485953ull, 0x0000000000000001ull},
    Guid{0x524f434b50485356ull, 0x0000000000000001ull}};

// 너겟 키 머리의 정체성이다(너겟 값 — 머리·hull byte — 의 뜻이 바뀌면 버전을 올린다).
inline constexpr NuggetProcessorId PhysicsAssetNuggetProcessorId{
    Guid{0x524f434b50485953ull, 0x0000000000000001ull},
    Guid{0x524f434b5048534eull, 0x0000000000000001ull}};

// 너겟 머리 판이다(머리 = 판 u32, convex 수 u32, convex마다 hull byte 수 u64 — 0은 거부된 hull,
// 그 뒤 0이 아닌 hull 값이 convex 순이다).
inline constexpr uint32 PhysicsAssetNuggetHeaderVersion = 1;

// physics asset 쿠킹 처리기다(TypeIdOf<PhysicsAsset>()에 등록). 한 스레드에서 쓴다(쿠킹 실행기와
// 같다). Cook 오류: PhysicsAsset이 아님 TypeMismatch, 원본 bulk 없음 InvalidArgument(진단 None),
// body 수가 PhysicsAssetMaxBodies 초과 InvalidArgument(진단 InvalidSource, detail = body 수 — 그
// 밖의 에셋 규칙 검증은 로드가 한다), convex 점 bulk를 못 읽음 InvalidSource(그 오류 — detail =
// convex 위치), 쿠킹 API의 거부가 아닌 오류(할당 실패 등 — 진단 None), 쓰기 오류, verify 불일치
// InvalidArgument(진단 NuggetMismatch), required 너겟 캐시의 Get·Reject·Put 오류.
class ROCKS_MESHTOOLS_API PhysicsAssetCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return PhysicsAssetCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 쿠킹 형상 형식(물리 라이브러리 판·commit·patch·schema·축·단위·margin — UE
    // GetGeometryDDCKey와 같이)을 패키지 cookKey에 넣는다(9.9.3절 — 형식이 바뀌면 다시 굽는다).
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    // hull과 형식이 쓰는 프로젝트 물리 설정을 둔다(실행 중 장면의 PhysicsSettings와 같아야 쿠킹
    // hull이 맞는다). 쿠킹 전에 부른다. 오류: PhysicsSettings::Validate 거부(InvalidArgument — 값은
    // 그대로).
    //
    // 사용 예:
    //   PhysicsSettings physics;
    //   physics.collisionMarginFraction = 0.08f;
    //   if (auto set = physicsCook.SetPhysicsSettings(physics); !set) { /* 설정 오류 */ }
    Result<void> SetPhysicsSettings(const PhysicsSettings& settings) noexcept;

    // 쿠킹이 쓰는 물리 설정이다(SetPhysicsSettings 값, 없으면 코드 기본값).
    const PhysicsSettings& GetPhysicsSettings() const noexcept {
        return physics_;
    }

    // 구운 hull 수다(시험 — 너겟 적중이면 오르지 않는다, 거부된 hull도 센다).
    uint64 Builds() const noexcept {
        return builds_;
    }

    // 마지막 Cook이 만든 SCC key다(시험 — 너겟 캐시가 없었으면 앞 값 그대로).
    const ContentHash& LastNuggetKey() const noexcept {
        return lastKey_;
    }

private:
    PhysicsSettings physics_{};
    mutable uint64 builds_ = 0;
    mutable ContentHash lastKey_{};
};

// 설정 문맥(호스트 HostSettings)의 PhysicsSettings를 processor에 넘긴다(제품 쿠킹 등록이 Register
// 전에 부른다 — 정적 메시와 같은 규칙). 설정 없이 기본값으로 굽지 않는다: 오류(Error 로그):
// settings가 null(InvalidArgument), PhysicsSettings가 등록되지 않음(NotFound), SetPhysicsSettings
// 거부(InvalidArgument). 실패하면 processor 값은 그대로다.
//
// 사용 예:
//   if (auto set = ConfigurePhysicsAssetCookPhysics(processor, host.settings); !set) { ... }
ROCKS_MESHTOOLS_API Result<void>
ConfigurePhysicsAssetCookPhysics(PhysicsAssetCookProcessor& processor,
                                 const config::ConfigContext* settings) noexcept;

// state(PhysicsAssetCookProcessor*)를 TypeIdOf<PhysicsAsset>()에 등록한다(제품 쿠킹 등록). 오류:
// null state InvalidArgument, 등록 표의 오류.
ROCKS_MESHTOOLS_API Result<void>
RegisterPhysicsAssetCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
