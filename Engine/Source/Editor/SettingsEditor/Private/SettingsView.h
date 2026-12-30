#pragma once

#include "SettingsContainer.h"
#include "StartupProjectLayout.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Button;
class HorizontalStack;
class Hyperlink;
class MessageDialog;
class Splitter;
class TextLabel;
class TextShaper;
class TreeView;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class InspectorClassLayouts;
class InspectorValueEditors;
class InspectorView;
class SettingsNotices;
class SettingsSession;
struct SettingsCatalogSection;
class SettingsTreeSource;
class StartupProject;

// 범주 트리 키의 범주 표지다(절 키는 카탈로그 번호 + 1이라 이 bit가 없다).
inline constexpr uint64 SettingsTreeCategoryBit = uint64{1} << 63;

// 보이는 절이 없다는 카탈로그 번호다.
inline constexpr uint32 SettingsViewNoSection = NumericLimits<uint32>::Max();

// 설정 보기 인자다. 참조·포인터는 보기보다 오래 산다(세션은 SettingsSessionHost, 등록부는
// Inspector 모듈). viewId는 Inspector 보기 식별자(패널 ID 상수)다.
struct SettingsViewArgs {
    SettingsSession* session = nullptr;
    SettingsContainer container = SettingsContainer::ProjectSettings;
    const InspectorValueEditors* editors = nullptr;
    const InspectorClassLayouts* layouts = nullptr;
    StringView viewId{};
    // 쓰기 알림이다(절 머리 Restart Now — null이면 재시작 줄이 없다, 31장 세부 14 c3).
    SettingsNotices* notices = nullptr;
    // "Load on Startup" 행의 설정과 저장 실패를 알릴 곳이다(43장 STD262 — null이면 행이 없다). 둘
    // 다 보기보다 오래 산다(셸 수명).
    StartupProject* startupProject = nullptr;
    EditorNotifications* notifications = nullptr;
};

// 설정 화면 보기다(Docs/Design/RocksStrata 31장 31.3·세부 13 — UE SSettingsEditor): 왼쪽은 한
// 컨테이너의 범주 → 절 트리, 오른쪽은 고른 절의 머리(제목·설명), 안내 줄, Inspector 보기(대리
// 객체 — 다름·되돌리기는 세션 hook)다. 처음에는 첫 절을 고른다. 쓸 수 없는 절·형식 없는 절은 읽기
// 전용으로 보이고 안내 줄이 이유를 말한다. 소유 스레드(편집기 UI 스레드) 전용이고 세션보다 먼저
// Release로 대상을 놓는다(패널이 부른다).
class SettingsView final : public ui::Element {
    ROCKS_UI_ELEMENT(SettingsView, ui::Element)

public:
    SettingsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                 ui::Platform platform) noexcept;
    ~SettingsView() noexcept override;

    SettingsView(const SettingsView&) = delete;
    SettingsView& operator=(const SettingsView&) = delete;

    // 트리·머리·Inspector 보기를 만들고 첫 절을 보인다. 한 번만 부른다(AlreadyExists). 오류:
    // 세션·등록부가 없거나 셰이퍼가 없으면 InvalidArgument, 부품 만들기 오류, 할당 실패.
    Result<void> Initialize(const SettingsViewArgs& args) noexcept;

    // type의 절을 고르고 보인다(트리 고르기도 맞춘다). 오류: 이 컨테이너에 없는 절 NotFound,
    // 초기화 전 NotReady. 절을 열지 못한 것은 오류가 아니다(안내 글을 보인다 — Warning은 세션이
    // 남겼다).
    Result<void> Select(TypeId type) noexcept;

    // 보이는 절이다(없으면 빈 TypeId).
    TypeId SelectedType() const noexcept {
        return selected_;
    }

    // 고른 절이 편집 가능하게 보이는지다(쓸 수 있는 층·형식이 있고 열렸다).
    bool IsEditable() const noexcept {
        return editable_;
    }

    // 대상을 놓는다(세션 문서 구독을 푼다 — 세션을 놓기 전에 부른다). 열린 Reset 확인 대화상자는
    // 취소로 닫는다. 그 뒤 보기는 비어 있다.
    void Release() noexcept;

    // 세션 쓰기 수가 바뀌었으면 저장 줄을 다시 본다(31장 세부 14 c2 — 패널이 프레임마다 부른다).
    void Refresh() noexcept;

    // 저장 파일(없으면 그 폴더)을 OS 파일 관리자에서 보인다(Show in Explorer). 오류: 저장 줄이
    // 없음(쓸 수 없는 절) NotFound, platform::RevealInFileManager 오류(Warning을 남긴다).
    Result<void> RevealSaveFile() noexcept;

    // Reset to Defaults를 묻는다(MessageDialog YesNo — Yes면 ApplyReset). 오류: 쓸 수 없는 절
    // PermissionDenied, 대화상자 만들기·열기 오류(창 밖 NotReady).
    Result<void> RequestReset() noexcept;

    // 고른 절의 필드를 대상 층에서 지운다(SettingsSession::ResetSection — 실패는 Warning). 오류:
    // 쓸 수 없는 절 PermissionDenied, 세션 오류.
    Result<void> ApplyReset() noexcept;

    // 저장 줄 글자다(숨김이면 빈 Text — 시험·self-test).
    const Text& SaveLine() const noexcept {
        return saveLine_;
    }

    // 저장 파일 경로다(저장 줄이 없으면 빈 글자).
    StringView SavePath() const noexcept {
        return savePath_.View();
    }

    // 절 머리가 보이는 재시작 대기 수다(숨김이면 0).
    uint32 PendingRestarts() const noexcept {
        return pendingRestarts_;
    }

    ui::Button* ResetButton() const noexcept {
        return reset_.Get();
    }

    InspectorView* Inspector() const noexcept {
        return inspector_.Get();
    }

    ui::TreeView* Tree() const noexcept {
        return tree_.Get();
    }

    // 안내 줄 글자다(비었으면 숨김 — 시험·self-test).
    const Text& Notice() const noexcept {
        return notice_;
    }

    // 트리 원본·행이 쓴다.
    uint32 CategoryCount() const noexcept {
        return static_cast<uint32>(categoryLabels_.Size());
    }

    uint32 CategorySectionCount(uint64 key) const noexcept;
    uint64 CategorySectionKey(uint64 key, uint32 index) const noexcept;
    // key 행의 표시 글자다(모르는 키면 null).
    const Text* TreeLabel(uint64 key) const noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 카탈로그에서 이 컨테이너의 범주·절 목록과 표시 글자를 만든다.
    Result<void> BuildModel() noexcept;
    Result<void> BuildParts() noexcept;
    // 카탈로그 index 절을 보인다(머리·안내·Inspector 대상).
    void ShowSection(uint32 index) noexcept;
    // 머리 제목·설명·안내와 Inspector 대상을 section에 맞춘다(ShowSection 몸통).
    void ShowSectionBody(const SettingsCatalogSection& section) noexcept;
    void OnTreeSelection() noexcept;
    // 안내 줄을 text로 바꾼다(빈 Text면 숨긴다).
    void SetNotice(const Text& text) noexcept;
    // 저장 줄("Saved to …")과 Reset 단추 켜짐을 고른 절에 맞춘다(31장 세부 14 c2).
    void RefreshSaveLine() noexcept;
    // 단추 줄 재시작 대기 글을 세션 대기 수에 맞춘다(알림이 없으면 숨긴다).
    void RefreshRestartLine() noexcept;
    Result<void> BuildHeaderRows(ui::VerticalStack& details) noexcept;
    // 라벨을 묶는다(실패는 Warning).
    void BindLabel(ui::TextLabel& label, const Text& text, float fontSize) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    SettingsViewArgs args_{};
    // 범주 표시 글자·첫 절 자리·절 수다(categorySections_의 구간 — 카탈로그 순서).
    Array<Text> categoryLabels_;
    Array<uint32> categoryFirst_;
    Array<uint32> categoryCount_;
    // 범주 순서로 늘어놓은 이 컨테이너의 카탈로그 절 번호다.
    Array<uint32> categorySections_;
    // 카탈로그 번호마다의 절 표시 글자다(다른 컨테이너 절은 빈 Text).
    Array<Text> sectionLabels_;
    SharedPtr<SettingsTreeSource> source_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::VerticalStack> details_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::TextLabel> description_;
    SharedPtr<ui::TextLabel> noticeLabel_;
    // Loading & Saving 절에 끼우는 사용자 정의 행이다. Inspector 보기가 배열과 배치를 빌리므로 먼저
    // 선언해 나중에 부순다.
    StartupProjectLayout startupLayout_;
    InspectorInstanceLayout instanceLayouts_[1] = {};
    SharedPtr<InspectorView> inspector_;
    // 절 머리 저장 줄(글자·Show in Explorer)과 단추 줄(Reset to Defaults)이다.
    SharedPtr<ui::HorizontalStack> saveRow_;
    SharedPtr<ui::TextLabel> saveLabel_;
    SharedPtr<ui::Hyperlink> reveal_;
    SharedPtr<ui::HorizontalStack> actionRow_;
    SharedPtr<ui::Button> reset_;
    // 단추 줄 재시작 대기 글과 Restart Now 링크다(31장 세부 14 c3 — 대기가 있을 때만).
    SharedPtr<ui::TextLabel> restartLabel_;
    SharedPtr<ui::Hyperlink> restartLink_;
    uint32 pendingRestarts_ = 0;
    SharedPtr<ui::MessageDialog> dialog_;
    Text notice_{};
    Text saveLine_{};
    String savePath_;
    // 저장 줄을 마지막으로 맞춘 때의 세션 쓰기 수다(SettingsWriteReport::writes).
    uint32 seenWrites_ = 0;
    // 보이는 절의 카탈로그 번호다(없으면 SettingsViewNoSection).
    uint32 selectedIndex_ = SettingsViewNoSection;
    TypeId selected_{};
    ObjectHandle shown_{};
    bool editable_ = false;
    // 보기가 트리 고르기를 맞추는 중이다(고르기 알림을 다시 처리하지 않는다).
    bool syncingTree_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
