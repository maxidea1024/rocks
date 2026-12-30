#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformGrid.h"
#include "MaterialPlatforms.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class Element;
class MenuBuilder;
class ScrollView;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialPlatformChoice;
class MaterialPlatformStats;
struct MaterialPlatformNotice;

// Platform Stats 탭의 내용이다: 단추 줄, 알림, 표(Docs/Design/MaterialEditor 14.6절 — UE
// SMaterialEditorStatsWidget).
//
// 사용 예:
//   if (auto started = tab->Start({.stats = stats, .choice = choice, .shaper = shaper,
//                                  .platform = platform}); !started) { return started; }
//   ... 프레임마다 stats->Update(...) 뒤에 tab->Update(isTabShown);
//   tab->Stop();                   // stats와 choice를 놓기 전에
//
// 수명: 내용은 탭 생성기가 쥐어 이 객체보다 오래 살 수 있다. UI 스레드 전용이다.
class MaterialPlatformStatsTab final {
public:
    struct Args {
        // 둘 중 하나라도 없으면(형식을 읽지 못함) 안내만 보인다. Stop까지 산다.
        const MaterialPlatformStats* stats = nullptr;
        MaterialPlatformChoice* choice = nullptr;
        // Settings 메뉴에서 파생 인스턴스를 다루는 방법을 고를 수 있는가다(머티리얼 창).
        bool hasDerivedInstances = false;
        SharedPtr<ui::TextShaper> shaper;
        ui::Platform platform{};
    };

    explicit MaterialPlatformStatsTab(Allocator& allocator) noexcept;
    ~MaterialPlatformStatsTab() noexcept;

    MaterialPlatformStatsTab(const MaterialPlatformStatsTab&) = delete;
    MaterialPlatformStatsTab& operator=(const MaterialPlatformStatsTab&) = delete;

    // 내용을 짓는다. 표는 보이는 첫 Update가 채운다. 오류: 셰이퍼 없음이나 두 번째 부름
    // InvalidArgument, 할당 실패. 실패하면 시작하지 않은 상태다.
    Result<void> Start(Args&& args) noexcept;
    // 모델에서 손을 떼고 단추를 끈다(여러 번 불러도 된다). 보이던 표는 남는다.
    void Stop() noexcept;

    // 탭의 내용이다(시작하지 않았으면 null).
    SharedPtr<ui::Element> Content() const noexcept;

    // 탭이 보일 때 바뀐 결과로 표를 다시 채운다.
    void Update(bool isShown) noexcept;
    bool NeedsFrames(bool isShown) const noexcept;

    const MaterialPlatformGrid& Grid() const noexcept {
        return grid_;
    }

    ui::ActionButton* CopyButton() const noexcept {
        return copy_.Get();
    }

    ui::ActionButton* SettingsButton() const noexcept {
        return settings_.Get();
    }

    // 보이는 알림의 수다(시험·self-test).
    usize NoticeCount() const noexcept;

private:
    Result<void> BuildButtons(const Args& args) noexcept;
    void Refresh() noexcept;
    Result<void> ShowNotices(Span<const MaterialPlatformNotice> notices) noexcept;
    Result<SharedPtr<ui::Element>> MakeNotice(const MaterialPlatformNotice& notice) const noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingsMenu() noexcept;
    // 갈래의 형식을 체크 항목으로 더한다.
    Result<void> FillPlatforms(ui::MenuBuilder& menu, MaterialPlatformCategory category) noexcept;
    Result<void> FillQualities(ui::MenuBuilder& menu) noexcept;
    void AddDerivedChoices(ui::MenuBuilder& menu) noexcept;
    void TogglePlatform(const MaterialPlatform& platform) noexcept;
    void ToggleQuality(material::MaterialQualityLevel quality) noexcept;
    void CopyStats() noexcept;

    Allocator& allocator_;
    const MaterialPlatformStats* stats_ = nullptr;
    MaterialPlatformChoice* choice_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_{};
    bool hasDerivedInstances_ = false;
    SharedPtr<ui::VerticalStack> content_;
    SharedPtr<ui::ActionButton> copy_;
    SharedPtr<ui::ActionButton> settings_;
    SharedPtr<ui::ScrollView> noticeScroll_;
    SharedPtr<ui::VerticalStack> notices_;
    MaterialPlatformGrid grid_;
    // Copy Stats가 복사할 글이다.
    String copyText_;
    // 마지막으로 채운 모델의 Revision이다(0은 아직 채우지 않았다).
    uint64 shownRevision_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
