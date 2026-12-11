#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetEditingListener.h>
#include <Object/AssetId.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class Element;
class MessageDialog;
class TextShaper;
class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetDocument;
class AssetKindRegistry;
class ShellAssetBrowsing;
class ShellAssetEditing;
class ShellExtensions;

// 일반 에셋 창 크기다(논리 픽셀 — Details 하나라 세로로 길다, 33.10절 4).
inline constexpr uint32 AssetWindowWidth = 480;
inline constexpr uint32 AssetWindowHeight = 640;

// 일반 에셋 창들이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD150·33.10절 4 — UE
// FSimpleAssetEditor). 종류 등록부의 대체 여는 쪽이 되어 여는 함수가 없는 종류의 에셋을 연다.
// 에셋마다 창 하나(주 창이 owner인 비모달 창, 최소화·최대화 가능)이고 내용은 셸 확장의 에셋 세부
// 공장(Inspector)이 만든다.
//
// - 열기: 같은 에셋 창이 있으면 앞으로 가져온다. 없으면 ShellAssetEditing::Open → 대표 객체 →
//   공장 → 창 더하기다. 실패는 Error 로그와 오류 대화상자다(여는 쪽 몫 — AssetOpener 계약).
// - 제목: 에셋 이름, dirty면 "*"(Tick이 바뀔 때만 고친다).
// - 명령: 창마다 Undo·Redo(Strata.Generic — 레벨 세션 편집 명령에 그 문서 header)와 Save
//   (Strata.AssetEditor — 그 에셋 저장, 실패는 오류 대화상자).
// - 닫기: 창을 닫으면 내용 release → 문서 닫기(패키지는 dirty 그대로 남는다). 패키지가 닫히거나
//   공장이 빠지면 내용 release 뒤 다음 Step에 창을 닫는다.
//
// 사용 예(셸 RunWindows — 주 창을 만든 뒤):
//   ShellAssetWindows assetWindows(allocator, assetEditing, extensions, shellCommands.Generic(),
//                                  shellCommands.AssetEditor(), commands.Bindings(), shaper,
//                                  &assetBrowsing, headless);
//   (void)assetWindows.Attach(windows, *primary, content.root, kinds);
//   ROCKS_ON_SCOPE_EXIT { assetWindows.Detach(); };   // 창 집합·에셋 편집 세션보다 먼저
//   ... 프레임 갱신: assetWindows.Tick();
//
// 수명: 편집 세션·확장 등록부·명령 셋·바인딩·창 집합·종류 등록부는 Detach까지 산다. UI 스레드
// 전용이다.
class ShellAssetWindows final : public ui::UiWindowSetListener,
                                private AssetEditingListener,
                                private AssetDetailsListener {
public:
    // hidden이면 창을 숨긴 채 만든다(사람 없는 실행 — 캡처는 된다).
    ShellAssetWindows(Allocator& allocator, ShellAssetEditing& editing, ShellExtensions& extensions,
                      const ui::CommandSet& generic, const ui::CommandSet& assetEditor,
                      const ui::BindingManager& bindings, SharedPtr<ui::TextShaper> shaper,
                      ShellAssetBrowsing* browsing, bool hidden) noexcept;
    ~ShellAssetWindows() noexcept override;

    ShellAssetWindows(const ShellAssetWindows&) = delete;
    ShellAssetWindows& operator=(const ShellAssetWindows&) = delete;

    // 창 집합·owner 주 창·대화상자 기준(주 창 내용)을 달고 대체 여는 쪽을 건다. 편집 세션이
    // 시작되지 않았으면 NotReady(대체 여는 쪽 없음). 오류: 두 번째 호출 AlreadyExists,
    // listener·여는 쪽 걸기의 오류(건 것은 되돌린다).
    Result<void> Attach(ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const SharedPtr<ui::Element>& anchor, AssetKindRegistry& kinds) noexcept;

    // 열린 창의 내용을 놓고 문서를 닫고 집합·여는 쪽에서 뗀다(창은 집합이 닫는다). 붙지 않았으면
    // 아무것도 하지 않는다.
    void Detach() noexcept;

    // id 에셋 창을 연다(있으면 앞으로). 오류: Attach 전 NotReady, 공장 없음 NotFound, 편집 세션
    // Open의 오류, 대표 객체 찾기·공장·창 만들기의 오류(만든 것은 되돌린다). 실패 알림은 여기서
    // 한다.
    Result<void> Open(AssetId id) noexcept;

    // 다음 Step에 id 창을 닫는다(없으면 NotFound — self-test).
    Result<void> Close(AssetId id) noexcept;

    // 프레임 갱신: 제목을 맞추고 지난 프레임에 빠진 창 내용의 lease를 놓는다.
    void Tick() noexcept;

    // 열린 창 수다(닫히는 중인 창 포함).
    usize Count() const noexcept {
        return entries_.Size();
    }

    // id 창과 내용이다(없거나 닫히는 중이면 null — self-test).
    ui::UiWindow* FindWindow(AssetId id) const noexcept;
    ui::Element* FindContent(AssetId id) const noexcept;
    AssetDocument* FindDocument(AssetId id) const noexcept;
    // id 창에 마지막으로 건 제목이다(없으면 빈 값 — self-test).
    StringView FindTitle(AssetId id) const noexcept;

    bool ShouldCloseWindow(ui::UiWindow& window) noexcept override;
    Result<void> OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept override;
    void OnWindowRemoved(ui::UiWindow& window) noexcept override;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : title(allocator) {
        }

        AssetId id{};
        ui::UiWindow* window = nullptr;
        // 열린 문서다(내용을 놓고 문서를 닫았으면 null).
        AssetDocument* document = nullptr;
        AssetDetailsContent content{};
        SharedPtr<ui::CommandList> generic;
        SharedPtr<ui::CommandList> assetEditor;
        // 마지막으로 건 제목 글자다.
        String title;
        bool closing = false;
    };

    void OnDocumentClosing(AssetDocument& document) noexcept override;
    void OnAssetDetailsReleasing() noexcept override;

    // 창을 만들어 entry를 채운다(Open 몫).
    Result<void> OpenNew(AssetId id) noexcept;
    Result<void> MakeCommands(Entry& entry) noexcept;
    // 내용을 놓고(release) 문서를 닫는다(entry.document가 null이 된다 — 패키지는 남는다).
    void ReleaseDocument(Entry& entry) noexcept;
    Entry* FindEntry(AssetId id) const noexcept;
    Entry* FindWindowEntry(const ui::UiWindow& window) const noexcept;
    Result<void> BuildTitle(const Entry& entry, String& out) const noexcept;
    void SyncTitle(Entry& entry) noexcept;
    void Step(AssetId id, bool undo) noexcept;
    bool CanStep(AssetId id, bool undo) const noexcept;
    void Save(AssetId id) noexcept;
    bool CanSave(AssetId id) const noexcept;
    void ShowError(const Text& message) noexcept;

    Allocator& allocator_;
    ShellAssetEditing& editing_;
    ShellExtensions& extensions_;
    const ui::CommandSet& generic_;
    const ui::CommandSet& assetEditor_;
    const ui::BindingManager& bindings_;
    SharedPtr<ui::TextShaper> shaper_;
    ShellAssetBrowsing* browsing_ = nullptr;
    // Attach가 받은 종류 등록부다(에셋 칸 메뉴 Edit — Detach까지).
    AssetKindRegistry* kinds_ = nullptr;
    ui::UiWindowSet* windows_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    SharedPtr<ui::Element> anchor_;
    AssetKindToken fallback_;
    Array<UniquePtr<Entry>> entries_;
    // 빠진 창 내용의 lease다(창이 내용을 놓은 다음 Tick에 놓는다 — 내용 코드 보존).
    Array<ModuleLease> retired_;
    SharedPtr<ui::MessageDialog> message_;
    uint64 requestId_ = 0;
    bool hidden_ = false;
    bool listening_ = false;
};

} // namespace rocks::editor
