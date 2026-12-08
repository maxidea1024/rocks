#pragma once

#include "../Model/AssetBrowserModel.h"
#include "AssetFolderSource.h"
#include "AssetListSource.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::editor {

class EditorAssetSession;
class ShellAssetEvents;

// Asset Browser 패널 내용이다(Docs/Design/RocksStrata 22장 ST8a3 뼈대 — UE SContentBrowser의 경로
// 보기 + 에셋 보기): 왼쪽 폴더 트리, 오른쪽 고른 폴더 바로 아래 에셋 목록이다. 읽기만 한다(조작은
// ST8a4·ST8a5). 셸 에셋 알림을 구독해 revision이 바뀌면 모델을 다시 만든다.
//
// 수명: session·events는 이 패널보다 오래 산다(셸이 독 영역·등록부·창 집합보다 먼저 만든다 —
// PanelContext). 소멸자가 구독을 푼다. UI 스레드 전용이다.
class AssetBrowserPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserPanel, ui::Element)

public:
    AssetBrowserPanel(Allocator& allocator, EditorAssetSession& session, ShellAssetEvents& events,
                      SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetBrowserPanel() noexcept override;

    // 트리·목록을 만들고 알림을 구독한 뒤 첫 모델을 만든다. 오류: 할당 실패, 두 번 부르면
    // AlreadyExists(모델 만들기 실패는 Error 로그 — 빈 패널로 남고 다음 revision에 다시 한다).
    Result<void> Initialize() noexcept;

    // 셸 self-test 검사다(22.4절 6): `/Engine` 폴더가 트리 뿌리로 있고, 모두 펼치면 폴더마다 트리
    // 줄이 있고, 트리에서 폴더를 고르면(선택 통지 경로) 모델이 그 폴더를 고르고 목록 줄이 모델
    // 에셋과 하나씩 맞고, 모든 색인 항목의 디렉터리가 폴더로 있다(보인 수 = 색인 수, 0 아님).
    // 실패한 검사마다 Error 로그다. 끝나면 뿌리만 펼치고 원래 고른 폴더로 돌아간다.
    bool SelfCheck() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 모델을 다시 만들고 트리·목록을 새로 고친다(고른 폴더까지 펼치고 고른다).
    void Rebuild() noexcept;
    // 트리 선택을 모델의 고른 폴더에 맞춘다(선택 알림을 다시 타지 않는다).
    void SyncSelection() noexcept;
    // folder를 펼친다(실패는 Warning).
    void Expand(uint32 folder) noexcept;
    void OnFolderSelectionChanged() noexcept;

    Allocator& allocator_;
    EditorAssetSession& session_;
    ShellAssetEvents& events_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetBrowserModel model_;
    AssetFolderSource folderSource_;
    AssetListSource listSource_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::ListView> list_;
    uint64 subscription_ = 0;
    bool syncing_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
