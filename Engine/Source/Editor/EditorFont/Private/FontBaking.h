#pragma once

#include "FontBakeDialog.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Dialogs/EditorQuestion.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <Font/FontEnums.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/AppReturnType.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class AssetWindowReimport;
class ShellExtensions;

// 글꼴을 굽는 창의 서비스다. 포인터는 모두 Release까지 산다. window는 null일 수 있다(시험).
// reimport가 null이면 굽지 못한다.
struct FontBakingArgs {
    AssetDetailsArgs details{};
    ShellExtensions* extensions = nullptr;
    AssetWindowReimport* reimport = nullptr;
    AssetEditorWindow* window = nullptr;
};

// 열린 Font를 다시 굽거나 종류를 바꾼다(Docs/Design/Font 17.6절). 잃는 것이 있으면 먼저 묻고, 굽기
// 설정이 필요하면 Bake Settings 창을 연다. 어느 단계에서든 취소하면 아무것도 바뀌지 않는다.
//
// 사용 예:
//   auto baking = SharedPtr<FontBaking>::TryMake(memory, memory, Move(args));
//   if (baking.Value()->CanBake()) { baking.Value()->RequestBake(docks, hasEditedPages); }
//   baking.Value()->RequestType(docks, FontCacheType::Prebaked);
//   ...
//   baking.Value()->Release();               // 문서를 닫기 전
//
// 수명: SharedPtr로 쥔다. 열린 창은 닫히는 프레임까지 남으므로 allocator는 글꼴 창보다 오래 산다.
// UI 스레드 전용이다.
class FontBaking final : public EnableSharedFromThis<FontBaking> {
public:
    FontBaking(Allocator& allocator, FontBakingArgs&& args) noexcept;
    ~FontBaking() noexcept;

    FontBaking(const FontBaking&) = delete;
    FontBaking& operator=(const FontBaking&) = delete;

    // 기록된 파일과 설정으로 다시 구울 수 있는지다. 매 프레임 물어도 된다.
    bool CanReimport() const noexcept;
    // Bake Settings 창을 열 수 있는지다. 매 프레임 물어도 된다.
    bool CanBake() const noexcept;

    // 기록된 설정으로 다시 굽는다. 손질한 페이지가 있으면 먼저 묻는다.
    void RequestReimport(const SharedPtr<ui::Element>& from, bool hasEditedPages) noexcept;
    // Bake Settings 창을 연다. 구우면 종류는 그대로다.
    void RequestBake(const SharedPtr<ui::Element>& from, bool hasEditedPages) noexcept;
    // 종류를 바꾼다. 묻고, Prebaked로 바꿀 때는 이어서 Bake Settings 창을 연다. 이미 그 종류면
    // 아무것도 하지 않는다.
    void RequestType(const SharedPtr<ui::Element>& from, FontCacheType type) noexcept;

    // 열린 물음과 창을 닫고 문서를 놓는다.
    void Release() noexcept;

    // 묻는 중이거나 Bake Settings 창이 열려 있는지다.
    bool IsAsking() const noexcept;

    // 마지막에 연 Bake Settings 창이다. 연 적이 없으면 null이다(시험).
    const SharedPtr<FontBakeDialog>& Dialog() const noexcept {
        return dialog_;
    }

private:
    // 임포트 기록에서 읽은 굽기의 시작 값이다. 기록이 없으면 비어 있다.
    struct Recorded {
        explicit Recorded(Allocator& allocator) noexcept : source(allocator), options(allocator) {
        }

        String source;
        bool exists = false;
        Array<uint8> options;
    };

    Result<void> Ask(const SharedPtr<ui::Element>& from, Text&& title, Text&& message,
                     Delegate<void()>&& confirmed) noexcept;
    void OnAnswered(ui::AppReturnType answer) noexcept;
    Result<void> ReadRecorded(Recorded& out) const noexcept;
    Result<FontCacheType> ReadType() const noexcept;
    Result<void> OpenDialog(bool switchesType, bool hasEditedPages) noexcept;
    void Bake(const Result<FontBakeChoice>& choice, bool switchesType) noexcept;
    void StartReimport() noexcept;
    void MakeOnDemand() noexcept;
    void ShowFailed(ErrorCode error) const noexcept;

    Allocator& allocator_;
    FontBakingArgs args_;
    // 물음과 창을 띄울 곳이다.
    WeakPtr<ui::Element> from_{};
    EditorQuestion question_;
    // 묻는 동안 들고 있는, Yes면 이어서 할 일이다.
    Delegate<void()> confirmed_{};
    // 마지막에 고른 폴더를 기억한다. 첫 창이 만든다.
    SharedPtr<ImportFileDialog> files_{};
    SharedPtr<FontBakeDialog> dialog_{};
    bool released_ = false;
};

} // namespace rocks::editor
