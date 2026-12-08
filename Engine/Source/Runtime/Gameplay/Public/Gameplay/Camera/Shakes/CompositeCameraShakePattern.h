#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Gameplay/Camera/Shakes/CameraShakePattern.h>

namespace rocks {

// 자식 패턴을 순서대로 겹쳐 거는 shake 패턴이다(UE UCompositeCameraShakePattern —
// Docs/Design/EngineRuntime 37.8.2절). 끝나지 않은 자식마다 결과를 작업 view에 적용하고(배율·pitch
// 제한·재생 공간 모두 자식마다) 작업 view를 절대 결과로 돌려준다. 모든 자식이 끝나면 끝난다.
//
// 사용 예:
//   CompositeCameraShakePattern composite(allocator);
//   (void)composite.AddChild(Move(wave));
//   (void)composite.AddChild(Move(perlin));
class ROCKS_GAMEPLAY_API CompositeCameraShakePattern final : public CameraShakePattern {
public:
    explicit CompositeCameraShakePattern(Allocator& allocator) noexcept : children_(allocator) {
    }

    // 자식을 끝에 넣는다. 오류: null(InvalidArgument), 할당 실패.
    Result<void> AddChild(UniquePtr<CameraShakePattern> child) noexcept;

    usize ChildCount() const noexcept {
        return children_.Size();
    }

    CameraShakeInfo Info() const noexcept override;
    void Start(const CameraShakePatternStartParams& params) noexcept override;
    void Update(const CameraShakePatternUpdateParams& params,
                CameraShakePatternUpdateResult& result) noexcept override;
    void Scrub(const CameraShakePatternUpdateParams& params,
               CameraShakePatternUpdateResult& result) noexcept override;
    bool IsFinished() const noexcept override;
    void Stop(bool immediately) noexcept override;
    void Teardown() noexcept override;

private:
    Array<UniquePtr<CameraShakePattern>> children_;
};

} // namespace rocks
