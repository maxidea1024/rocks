#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelComponentDataCooker.h>
#include <Physics/PhysicsSettings.h>

namespace rocks {

struct SplineMeshCollisionSource;

// 스플라인 값이 너무 커서 휜 값이 유한하지 않은 형상을 뺐다는 쿠킹 경고의 setting이다(원소 번호와
// StaticMeshCookedTriangleWarningSetting이 쓰지 않는 값).
inline constexpr uint32 SplineMeshSkippedWarningSetting = NumericLimits<uint32>::Max() - 1;

// SplineMeshComponent의 레벨 componentData 행 쿠커다(Docs/Design/EngineRuntime 46.6절). 메시의
// 충돌을 컴포넌트의 곡선을 따라 휘어 물리 형상으로 굽는다(SplineMeshCookedCollision). 배포 빌드는
// 실행 중에 convex 껍질과 삼각형 형상을 만들지 않으므로 이 행이 없으면 구와 캡슐만 부딪힌다.
//
// - 컴포넌트에는 저장할 편집 소스가 없다. 편집 행 없이 쿠킹한다(CooksWithoutEditData).
// - 메시가 없거나, 쿠킹한 충돌이 필요 없다고 했거나, 충돌이 꺼져 있거나, 껍질과 삼각형이 하나도
//   없으면 행을 내지 않는다.
// - 저장 값은 컴포넌트가 등록될 때와 같은 규칙으로 고쳐 쓴다(SplineMeshComponent::CurveFor).
// - 물리가 거부한 형상은 빈 자리로 두고 쿠킹 경고를 남긴다(정적 메시 쿠킹과 같다). 행 너겟이
//   적중해도 경고한다(ReportCooked).
//
// 사용 예:
//   SplineMeshCollisionCooker cooker(allocator);
//   if (auto set = cooker.SetPhysicsSettings(projectPhysics); !set) { return set; }
//   auto added = levelCook.AddComponentDataCooker(TypeIdOf<SplineMeshComponent>(), cooker);
//
// 스레드: 쿠킹 실행기 스레드 전용이다. 쿠킹하는 동안 설정을 바꾸지 않는다. 마지막에 읽은 메시
// 하나의 충돌 소스를 쥔다(도로처럼 같은 메시가 이어지는 레벨에서 메시를 한 번만 빌드한다).
// allocator는 쿠커보다 오래 살아야 한다.
class ROCKS_MESHCOMPONENTCOOK_API SplineMeshCollisionCooker final
    : public LevelComponentDataCooker {
public:
    explicit SplineMeshCollisionCooker(Allocator& allocator) noexcept;
    ~SplineMeshCollisionCooker() override;

    SplineMeshCollisionCooker(const SplineMeshCollisionCooker&) = delete;
    SplineMeshCollisionCooker& operator=(const SplineMeshCollisionCooker&) = delete;

    // 형상을 만드는 물리 설정이다(기본은 코드 기본값). 실행 중 장면과 같은 프로젝트 설정을 넣는다.
    // 오류: PhysicsSettings::Validate의 오류(값은 그대로).
    Result<void> SetPhysicsSettings(const PhysicsSettings& settings) noexcept;

    // 메시 충돌 소스를 만든 횟수다(시험이 재사용을 본다).
    uint64 SourceBuildCount() const noexcept {
        return sourceBuilds_;
    }

    bool CooksWithoutEditData() const noexcept override {
        return true;
    }

    // 행 byte의 판, 물리 형상의 형식, 메시 빌드의 판을 쓴다.
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                               const AssetIndex& index) const noexcept override;

    // 안쪽 레벨이 의존하는 정적 메시마다 메시와 그 복잡 충돌 메시의 지문을 쓴다.
    Result<void> WriteEmbeddedLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                       const AssetIndex& index) const noexcept override;

    // 곡선의 값, 행을 낼지 정하는 값, 메시와 그 복잡 충돌 메시의 지문을 쓴다. 오류: 컴포넌트를 읽지
    // 못함, 할당 실패.
    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override;

    // 오류: 메시를 열거나 빌드하지 못함(BuildStaticMeshCollision — 진단 related = 메시), 물리
    // 라이브러리 오류, 할당 실패.
    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override;

    // 행에서 빠진 형상마다 Warning과 context.warnings의 InvalidSource를 남긴다(related = 메시,
    // setting = 원소 번호, StaticMeshCookedTriangleWarningSetting,
    // SplineMeshSkippedWarningSetting). 오류: 손상된 byte CorruptData, 할당 실패.
    Result<void> ReportCooked(CookContext& context, const LevelComponentCookInput& input,
                              Span<const uint8> bytes) const noexcept override;

private:
    // 메시의 충돌 소스다. 메시와 의존의 지문이 마지막에 읽은 것과 같으면 다시 만들지 않는다.
    Result<const SplineMeshCollisionSource*> Source(CookContext& context, const AssetIndex& index,
                                                    const AssetId& mesh) const noexcept;

    Allocator& allocator_;
    PhysicsSettings physics_{};
    mutable UniquePtr<SplineMeshCollisionSource> source_;
    mutable uint64 sourceBuilds_ = 0;
};

} // namespace rocks
