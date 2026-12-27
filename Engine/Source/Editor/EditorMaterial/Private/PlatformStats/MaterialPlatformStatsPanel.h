#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformStats.h"
#include "MaterialPlatformStatsTab.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class DockManager;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialPlatformChoice;
struct PanelSelfCheckContext;

// 창 하나의 Platform Stats다(Docs/Design/MaterialEditor 14.6절·15.5b절).
// 결과(MaterialPlatformStats) 와 화면(MaterialPlatformStatsTab)을 창의 독에 잇는다. 머티리얼 창과
// 인스턴스 창이 같이 쓴다.
//
// 사용 예:
//   (void)panel.Build({.sources = &sources, .choice = choice, .shaper = shaper});
//   (void)panel.Register(docks, MaterialEditorPlatformStatsTab);
//   ... 프레임마다 panel.Update(input);
//   panel.Release();
//
// 수명: Args의 포인터와 Sources가 가리키는 것은 Release까지 산다. UI 스레드 전용이다.
class MaterialPlatformStatsPanel final {
public:
    struct Args {
        // 견줄 에셋이다(옮겨 간다). 없거나 choice가 없으면 탭이 안내만 보인다. listDerived가 있으면
        // Settings 메뉴에 파생 인스턴스를 다루는 방법이 있다.
        MaterialPlatformStats::Sources* sources = nullptr;
        MaterialPlatformChoice* choice = nullptr;
        SharedPtr<ui::TextShaper> shaper;
    };

    // MaterialPlatformStats::Update에 넘길 지금 상태다.
    struct Input {
        uint64 materialRevision = 0;
        uint64 documentRevision = 0;
        bool canRead = false;
    };

    explicit MaterialPlatformStatsPanel(Allocator& allocator) noexcept;
    ~MaterialPlatformStatsPanel() noexcept;

    MaterialPlatformStatsPanel(const MaterialPlatformStatsPanel&) = delete;
    MaterialPlatformStatsPanel& operator=(const MaterialPlatformStatsPanel&) = delete;

    // 오류: 두 번째 부름 AlreadyExists, 셰이퍼 없음 InvalidArgument, 할당 실패.
    Result<void> Build(Args&& args) noexcept;
    // docks에 tab(산 동안 바뀌지 않는 이름)을 닫힌 채로 올린다. 오류: Build 전 NotReady, 독의 오류.
    Result<void> Register(const SharedPtr<ui::DockManager>& docks, StringView tab) noexcept;
    // 요청을 거두고 화면을 뗀다(여러 번 불러도 된다).
    void Release() noexcept;

    void Update(const Input& input) noexcept;
    bool NeedsFrames(const Input& input) const noexcept;
    // 탭이 앞에 보이는가다.
    bool IsShown() const noexcept;

    // 견줄 수 없으면 null이다.
    MaterialPlatformStats* Stats() const noexcept {
        return stats_.Get();
    }

    MaterialPlatformStatsTab* Tab() const noexcept {
        return tab_.Get();
    }

    MaterialPlatformChoice* Choice() const noexcept {
        return choice_;
    }

    // 고른 형식과 품질이 대상마다 만드는 열의 수다(self-test).
    usize ChosenColumns() const noexcept;
    // 보이는 결과가 다 모일 때까지 update와 프레임을 되풀이한다. 한도를 넘거나 이 셸이 셰이더를
    // 컴파일하지 못하면 거짓이다(self-test).
    bool WaitForCheck(const PanelSelfCheckContext& context,
                      const Delegate<void()>& update) const noexcept;

private:
    Allocator& allocator_;
    // 탭이 결과를 빌린다. Release가 탭을 먼저 멈춘다.
    UniquePtr<MaterialPlatformStats> stats_;
    SharedPtr<MaterialPlatformStatsTab> tab_;
    SharedPtr<ui::TextShaper> shaper_;
    MaterialPlatformChoice* choice_ = nullptr;
    SharedPtr<ui::DockManager> docks_;
    StringView name_{};
    // 마지막 Update의 것이다.
    uint64 materialRevision_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
