#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <Core/Result.h>
#include <WorldIntegration/Components/AnimationAttributeSettings.h>

namespace rocks {

class NamePool;

// 프로젝트 설정의 이름을 World의 이름으로 바꿔 둔, 속성을 섞는 방식이다. 설정을 바꾼 프로젝트의
// 스켈레탈 메시만 갖는다. WorldIntegration 비공개 타입이다.
//
// 사용 예:
//   if (auto updated = modes.Update(settings, names); !updated) { ... }
//   options.attributeModes = &modes.Table();
//
// 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshAttributeModes {
public:
    explicit SkeletalMeshAttributeModes(Allocator& allocator) noexcept;

    // 섞는 방식을 바꾸지 않는 설정인지다. 그때는 표가 필요 없다.
    static bool IsPlain(const AnimationAttributeSettings& settings) noexcept;

    // 표를 settings에 맞춘다. 앞에서 맞춘 것과 같으면 아무것도 하지 않는다. 오류: 할당 실패와 이름
    // 풀의 오류. 그때 표는 앞의 것이고 다음 호출이 다시 맞춘다.
    Result<void> Update(const AnimationAttributeSettings& settings, NamePool& names) noexcept;

    const AnimationAttributeBlendModeTable& Table() const noexcept {
        return table_;
    }

private:
    bool IsCurrent(const AnimationAttributeSettings& settings) const noexcept;

    AnimationAttributeBlendModeTable table_;
    // 표를 만든 설정이다.
    AnimationAttributeSettings applied_;
};

} // namespace rocks
