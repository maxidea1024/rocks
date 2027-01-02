#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <TargetProfiles/TargetProfile.h>

// LevelHlodData의 색인 태그와 쿠킹 규칙이다(Docs/Design/Hlod 5.5절). 굽기 결과는 게임에 나가지
// 않는다. 스트리밍 레벨의 쿠킹이 읽어 자기 셀로 옮기고, 쿠킹 대상은 HLOD 레벨이 쓰는 메시와
// 머티리얼뿐이다.
namespace rocks {

// LevelHlodData의 태그 hook을 건다: hlodLevel이 비지 않으면 HlodLevelTagKey. 돌려준 등록이 사는
// 동안 유효하다. 오류: 이미 건 타입 AlreadyExists, 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelHlodDataHooks(AssetTypeHookTable& table) noexcept;

// LevelHlodData 쿠킹 처리기의 정체성이다.
inline constexpr NuggetProcessorId LevelHlodDataCookProcessorId{
    Guid{0x484c4f4444415441ull, 0x0000000000000001ull},
    Guid{0x484c4f4444415456ull, 0x0000000000000001ull}};

// LevelHlodData 쿠킹 처리기다. 상태가 없다.
class ROCKS_LEVELASSETSEDITOR_API LevelHlodDataCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return LevelHlodDataCookProcessorId;
    }

    // HLOD 레벨은 거쳐 가고(그 레벨의 메시와 머티리얼이 대상이 된다) 나머지는 따라가지 않는다. 표가
    // 적은 층과 에셋에는 셀이 없어져 쓰지 않는 것도 있다.
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;

    // 레벨 옆 디렉터리에 있어 `/Game/Maps/` 같은 쿠킹에 딸려 온다.
    bool CanBeRuleRoot() const noexcept override {
        return false;
    }

    // 굽기 결과를 에셋 경로로 직접 쿠킹하려 한 것이다. 오류: 늘 InvalidArgument(Error 로그).
    Result<void> Cook(CookContext& context) const noexcept override;
};

// 처리기를 건다(state = LevelHlodDataCookProcessor*, 테이블보다 오래 산다). 오류: state가 null이면
// InvalidArgument, 테이블의 등록 오류.
ROCKS_LEVELASSETSEDITOR_API Result<void>
RegisterLevelHlodDataCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
