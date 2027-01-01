#pragma once

#include "CompositeFontEdits.h"
#include "CompositeFontView.h"
#include "EditedFontFile.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

class CharacterBlockChoices;

// 조합 글꼴 패널의 칸들이 나누는 것이다(Docs/Design/Font 17.5절). 패널이 만들고 칸들이 함께 쥔다.
// 패널이 놓이면 edits와 delegate를 비운다. 그 뒤에 불린 칸의 처리기는 아무것도 하지 않는다.
//
// UI 스레드 전용이다.
struct CompositeFontPanelContext {
    explicit CompositeFontPanelContext(Allocator& allocator) noexcept
        : allocator(allocator), view(allocator) {
    }

    // 고칠 수 있는가다. 놓였거나 읽기 전용이면 거짓이다.
    bool CanEdit() const noexcept {
        return edits != nullptr && edits->CanEdit();
    }

    // 편집의 결과를 받는다. 실패면 거짓을 주고 칸들을 지금 값으로 되돌리게 청한다. 그사이 바뀐 칸을
    // 고치려던 것(NotFound)은 조용히 버리고, 그 밖의 실패는 로그에 남긴다.
    bool Accept(const Result<void>& edited) noexcept;

    // name의 글자다. 오류: 할당 실패, 이 등록부의 이름이 아님.
    Result<void> WriteName(Name name, String& out) const noexcept;

    Allocator& allocator;
    // 셰이퍼, 클립보드, 글자 크기, 에셋 칸의 서비스다.
    InspectorRowUi ui{};
    CompositeFontEdits* edits = nullptr;
    NamePool* names = nullptr;
    const CharacterBlockChoices* blocks = nullptr;
    // 칸들이 지금 보이는 값이다. 칸을 다시 맞추기 전에 패널이 바꾼다.
    CompositeFontView view;
    // 다음 프레임에 모든 칸을 다시 맞춘다.
    Delegate<void()> requestSync{};
    // 다음에 맞출 때 이 entry의 이름을 고치기 시작한다(막 더한 것).
    Delegate<void(const FontFamilyRef&, uint32 entry)> renameEntry{};
    // 컴퓨터의 글꼴 파일을 골라 entry의 face로 가져온다. 비면 그 단추가 꺼진다.
    Delegate<void(const TypefaceEntryRef&)> chooseFile{};
    // face 자신에 잘못이 있는가다(ValidateFontFace).
    Delegate<bool(ObjectHandle face)> hasFaceErrors{};
    // face가 든 글꼴 파일이다. 오류: 읽지 못함.
    Delegate<Result<SharedPtr<const EditedFontFile>>(ObjectHandle face)> openFace{};
};

} // namespace rocks::editor
