#pragma once

#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/EqsDrawStyle.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

class DebugTextBatch;
class LineBatcher;

namespace detail {
class EqsDrawSource;
} // namespace detail

// EQS 질의의 기록 하나를 World에 그린다(Docs/Design/AiRuntime 16.3절, UE UEQSRenderingComponent).
// item마다 색을 입힌 공과 점수를 그린다. 그리는 자리는 item의 자리이고 component의 자리와 관계없다.
// 디버그 그리기가 빠지는 빌드에서는 아무것도 그리지 않는다.
//
// 사용 예(질의가 끝난 자리):
//   Array<SharedPtr<const EnvQueryRecord>> records(allocator);
//   (void)manager.RecordsOf(owner, records);
//   (void)world.With<EqsDrawComponent>(draw, [&](EqsDrawComponent& component) noexcept {
//       component.Show(records[0], EqsDrawStyle{});
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_AI_API EqsDrawComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 한 번에 그리는 item의 상한이다(UE EQSMaxItemsDrawn).
    static constexpr usize MaxDrawnItems = 2048;

    explicit EqsDrawComponent(Allocator& allocator) noexcept;
    ~EqsDrawComponent() noexcept override;

    // record를 그린다. 앞의 것은 놓는다. null이면 Clear와 같다. 같은 값으로 다시 불러도 된다.
    void Show(const SharedPtr<const EnvQueryRecord>& record, const EqsDrawStyle& style) noexcept;
    void Clear() noexcept;

    // 그리는 기록이다. 없으면 null이다.
    const SharedPtr<const EnvQueryRecord>& ShownRecord() const noexcept {
        return record_;
    }

    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Draw in the level editor only while the owning actor is selected.")
    bool drawOnlyWhenSelected = true;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

private:
    friend class detail::EqsDrawSource;

    // 지금 그려야 하는지다.
    bool IsShown() const noexcept;
    void DrawItems(LineBatcher& out) noexcept;
    void DrawLabels(DebugTextBatch& out) const noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() SharedPtr<const EnvQueryRecord> record_;
    ROCKS_NATIVE() EqsDrawStyle style_;
    ROCKS_NATIVE() UniquePtr<detail::EqsDrawSource> source_;
    // record_가 상한을 넘었다고 알렸다.
    ROCKS_NATIVE() bool warnedLimit_ = false;
};

} // namespace rocks
