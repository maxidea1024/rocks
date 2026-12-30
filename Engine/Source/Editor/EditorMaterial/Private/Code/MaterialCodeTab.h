#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class CodeEditor;
class DockManager;
class Element;
class MenuBuilder;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialDiagnosis;
class MaterialPlatformCode;
struct MaterialPlatform;

// 번역한 셰이더 코드를 읽기 전용으로 보이는 탭이다(Docs/Design/MaterialEditor 14.4절 MED90·MED94 —
// UE HLSL Code). 셰이더 컴파일 오류는 코드의 그 줄에 표시한다. 번역 오류가 있으면 코드 대신 안내를
// 보인다. 콤보로 다른 형식과 품질을 고르면 그 코드를 보인다(14.6a절 MED96). 그때는 오류를 표시하지
// 않는다.
//
// 수명: 내용은 탭 생성기가 쥐어 이 객체보다 오래 살 수 있다. UI 스레드 전용이다.
//
// 사용 예:
//   if (auto started = tab->Start({.diagnosis = &diagnosis, .shaper = shaper, .platform =
//   platform});
//       !started) { return started; }
//   tab->SetDocks(docks);          // ShowLine이 탭을 연다
//   ... 프레임마다 tab->Update(isTabShown);
//   tab->Stop();                   // 진단을 놓기 전에
class MaterialCodeTab final {
public:
    struct Args {
        // 없으면(번역 대상을 읽지 못함) 늘 안내를 보인다. Stop까지 산다.
        const MaterialDiagnosis* diagnosis = nullptr;
        // 고른 형식의 코드다(없으면 콤보가 없다). Stop까지 산다.
        MaterialPlatformCode* platformCode = nullptr;
        SharedPtr<ui::TextShaper> shaper;
        ui::Platform platform{};
    };

    explicit MaterialCodeTab(Allocator& allocator) noexcept;
    ~MaterialCodeTab() noexcept;

    MaterialCodeTab(const MaterialCodeTab&) = delete;
    MaterialCodeTab& operator=(const MaterialCodeTab&) = delete;

    // 내용을 짓는다. 코드는 보이는 첫 Update가 채운다. 오류: 셰이퍼 없음이나 두 번째 부름
    // InvalidArgument, 할당 실패. 실패하면 시작하지 않은 상태다.
    Result<void> Start(Args&& args) noexcept;
    // 진단과 도킹, 형식의 코드에서 손을 뗀다(여러 번 불러도 된다). 보이던 코드는 남는다.
    void Stop() noexcept;

    void SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept;

    // 탭의 내용이다(시작하지 않았으면 null).
    SharedPtr<ui::Element> Content() const noexcept;
    ui::CodeEditor* Editor() const noexcept {
        return editor_.Get();
    }

    ui::ActionButton* CopyButton() const noexcept {
        return copy_.Get();
    }

    // 형식과 품질의 콤보다(platformCode가 없으면 null).
    ui::ActionButton* PlatformButton() const noexcept {
        return choose_.Get();
    }

    ui::TextLabel* Notice() const noexcept {
        return notice_.Get();
    }

    // 코드 대신 안내를 보이는 중인지다(시험·self-test).
    bool IsShowingNotice() const noexcept;

    // 탭이 보일 때 바뀐 코드와 오류를 다시 채운다. 고른 형식의 코드는 부르는 쪽이 먼저 갱신한다.
    void Update(bool isShown) noexcept;
    bool NeedsFrames(bool isShown) const noexcept;

    // platform과 quality의 코드를 보인다. null이면 진단의 코드다. 다음 Update가 채운다.
    void Choose(const MaterialPlatform* platform, material::MaterialQualityLevel quality) noexcept;

    // 탭을 앞에 열고 진단의 코드에서 line(1부터)을 골라 보인다. revision은 그 줄을 읽은 때의
    // MaterialDiagnosis::CodeRevision이다. 그 뒤 코드가 바뀌었거나 코드가 없으면 탭만 연다. 멈춘
    // 뒤에는 아무 일도 하지 않는다.
    void ShowLine(uint32 line, uint64 revision) noexcept;

private:
    // 고른 형식의 코드를 보이는 중인가다.
    bool IsPlatformChosen() const noexcept;
    void Refresh() noexcept;
    void RefreshPlatform() noexcept;
    Result<void> BuildPlatformButton(const Args& args) noexcept;
    Result<SharedPtr<ui::Element>> MakePlatformMenu() noexcept;
    Result<void> FillQualities(ui::MenuBuilder& menu, const MaterialPlatform& platform) noexcept;
    // 콤보와 안내에 적을 이름이다.
    Text ChosenLabel() const noexcept;
    // 코드가 바뀌었으면 보던 자리를 지키며 바꾼다.
    Result<void> ShowSource(StringView source) noexcept;
    Result<void> ShowErrors() noexcept;
    void SetNotice(bool isNotice) noexcept;
    void SetNoticeText(const Text& text) noexcept;
    void CopyCode() noexcept;

    Allocator& allocator_;
    const MaterialDiagnosis* diagnosis_ = nullptr;
    MaterialPlatformCode* platformCode_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    WeakPtr<ui::DockManager> docks_;
    ui::Platform platform_{};
    SharedPtr<ui::VerticalStack> content_;
    SharedPtr<ui::ActionButton> copy_;
    SharedPtr<ui::ActionButton> choose_;
    SharedPtr<ui::TextLabel> notice_;
    SharedPtr<ui::CodeEditor> editor_;
    // 편집기에 넣은 원문이다.
    String shown_;
    // 마지막으로 채운 진단의 CodeRevision이다(0은 아직 채우지 않았다).
    uint64 shownRevision_ = 0;
    // 마지막으로 채운 MaterialPlatformCode의 Revision이다(0은 아직 채우지 않았다).
    uint64 shownPlatform_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
