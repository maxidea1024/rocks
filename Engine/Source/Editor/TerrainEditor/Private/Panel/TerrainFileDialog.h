#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainFileDialogKind.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <Localization/Text.h>
#include <Terrain/TerrainAllocator.h>
#include <UiCore/SystemModalService.h>

namespace rocks {

class TerrainFileFormatRegistry;

namespace ui {

class Element;
class TextShaper;
enum class AppReturnType : uint8;

} // namespace ui

// 높이나 칠 layer의 파일을 고르는 창이다(Docs/Design/Terrain 7.9.6절, 8.9.8절, 8.10.6절 — UE
// OnHeightmapFilenameButtonClicked). 등록된 형식으로 OS 파일 창을 연다. 열 파일이 타일 가운데
// 하나면 타일 전체를 쓸지 묻는다. 저장할 파일은 쓸 수 있는 형식만 보이고 묻지 않는다.
//
// 사용 예:
//   auto dialog = SharedPtr<TerrainFileDialog>::TryMake(allocator, allocator, panel, shaper,
//                                                       service.FileFormats(),
//                                                       TerrainFileDialogKind::Heightmap);
//   dialog.Value()->SetOnPicked(onPicked);        // 고른 경로(타일이면 자리 표시가 든 경로)
//   auto opened = dialog.Value()->Open(mode.ImportFolder());
//
// 수명: from(창을 띄울 자리와 문구의 언어를 정하는 요소), formats는 이 객체보다 오래 산다. 창이
// 열린 동안 이 객체가 사라지면 결과를 버린다. UI 스레드 전용이다.
class TerrainFileDialog final : public EnableSharedFromThis<TerrainFileDialog> {
public:
    using PickedCallback = Delegate<void(StringView)>;
    using AnswerCallback = Delegate<void(ui::AppReturnType)>;
    // 물음 창을 띄운다. 답은 answer로 온다. 오류: 띄우지 못함(answer는 불리지 않는다).
    using AskCallback = Delegate<Result<void>(Text message, AnswerCallback answer)>;

    TerrainFileDialog(Allocator& allocator, const ui::Element& from,
                      SharedPtr<ui::TextShaper> shaper, const TerrainFileFormatRegistry& formats,
                      TerrainFileDialogKind kind) noexcept;

    TerrainFileDialog(const TerrainFileDialog&) = delete;
    TerrainFileDialog& operator=(const TerrainFileDialog&) = delete;

    void SetOnPicked(PickedCallback&& picked) noexcept {
        picked_ = Move(picked);
    }

    // Save로 고른 경로를 받는다.
    void SetOnSaved(PickedCallback&& saved) noexcept {
        saved_ = Move(saved);
    }

    // 물음을 메시지 창 대신 받는다(시험).
    void SetOnAsk(AskCallback&& ask) noexcept {
        ask_ = Move(ask);
    }

    // 이번 프레임이 끝난 뒤 파일 창을 folder에서 연다. 비면 OS가 정한 폴더다. 오류(Warning):
    // 이미 열기로 했으면 Busy, 창에 붙지 않았으면 Unsupported, 할당 실패 OutOfMemory.
    Result<void> Open(StringView folder) noexcept;

    // 이번 프레임이 끝난 뒤 저장 창을 folder에서 연다. file의 이름(폴더는 버린다)이 처음 채워진다.
    // layer는 창의 제목에 보일 칠 layer의 이름이다(빈 값이면 보이지 않는다). 규칙과 오류는 Open과
    // 같다.
    Result<void> Save(StringView folder, StringView file, StringView layer = {}) noexcept;

    // 창을 열기로 하고 아직 답을 받지 않았는지다.
    bool IsPending() const noexcept {
        return isPending_;
    }

    // 고른 파일을 받는다. 타일 가운데 하나면 먼저 묻는다: Yes는 타일 전체, No는 그 파일이고,
    // 답하지 않고 닫으면 고르지 않은 것이다. 폴더를 읽지 못하거나 물을 수 없으면 Warning을 남기고
    // 그 파일을 쓴다.
    void TakeFile(StringView path) noexcept;

private:
    Result<void> Post(StringView folder, StringView fileName, StringView layer,
                      bool saves) noexcept;
    Text Title() const noexcept;
    void Run(const ui::SystemModalOwner& owner) noexcept;
    void Deliver() noexcept;
    Result<bool> ShowDialog(const ui::SystemModalOwner& owner) noexcept;
    // 저장할 때는 쓸 수 있는 형식만 담는다.
    Result<void> BuildFilters() noexcept;
    template <class FormatRef>
    Result<void> AddFilters(Span<const FormatRef> formats) noexcept;
    Result<void> Resolve(const Text& text, String& out) const noexcept;
    Result<void> Ask(Text&& message) noexcept;
    void Answer(ui::AppReturnType answer) noexcept;

    Allocator& allocator_;
    const ui::Element& from_;
    SharedPtr<ui::TextShaper> shaper_;
    const TerrainFileFormatRegistry& formats_;
    TerrainFileDialogKind kind_;
    PickedCallback picked_;
    PickedCallback saved_;
    AskCallback ask_;

    bool isPending_ = false;
    // 저장 창이다.
    bool isSaving_ = false;
    String folder_{TerrainAllocator()};
    String fileName_{TerrainAllocator()};
    // 저장 창의 제목에 보일 이름이다.
    String layer_{TerrainAllocator()};
    // Run이 고른 파일이다. Deliver가 꺼낸다.
    Array<String> files_{TerrainAllocator()};
    // 묻는 동안의 두 답이다.
    String single_{TerrainAllocator()};
    String tiled_{TerrainAllocator()};
    // 필터의 이름이다. 필터가 가리킨다.
    Array<String> names_{TerrainAllocator()};
    Array<desktop_dialogs::FileDialogFilter> filters_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
