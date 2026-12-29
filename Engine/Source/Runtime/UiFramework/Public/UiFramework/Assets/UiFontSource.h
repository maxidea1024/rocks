#pragma once

#include <Core/Result.h>
#include <TextLayout/CompositeFont.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Assets/UiAssetStatus.h>

namespace rocks::ui {

class FontSourceTable;

// 글꼴 키 하나의 지금 상태다(UiFontSource::Find).
struct UiFontState {
    UiAssetStatus status = UiAssetStatus::Loading;
    // Ready인 글꼴의 조합 기술이다. Ready인데 null이면 호스트 기본 글꼴을 쓰는 에셋이다. 소스의
    // 다음 갱신이나 그 키의 Release까지 유효하다.
    const text::CompositeFontSpec* spec = nullptr;
    // 상태나 판이 바뀌면 다른 값이다. 같은 값이면 앞에서 만든 글꼴을 그대로 쓴다.
    uint64 version = 0;
};

// 글꼴 에셋(FontStyle::font)을 조합 기술로 푸는 계약이다(Docs/Design/UiToolkit 53.21.5절). 글꼴로
// 글자를 만드는 FontText가 쓰고, 구현은 에셋 시스템을 아는 층이 준다. 시험은 가짜 구현을 쓴다.
//
// 구현 계약:
// - Acquire(key)는 그 키의 사용 수를 하나 올린다. 첫 사용이 읽기를 시작하고, 이미 메모리에 있는
//   에셋이면 그 자리에서 Ready가 된다. 읽지 못한 것은 오류가 아니라 Failed 상태다. 오류는 할당
//   실패와 종료한 뒤의 Destroyed다.
// - Release(key)는 하나 내리고, 0이 되면 글꼴을 놓는다. 여러 FontText가 한 소스를 쓸 수 있으므로
//   키마다 수를 센다.
// - Find는 쓰는 이가 없는 키에 Failed를 준다. 새 판을 읽는 동안에는 앞 판을 그대로 준다.
// - 어느 키든 상태나 판이 바뀌면 Revision이 오른다(줄지 않는다).
// - 바뀐 상태는 호스트가 프레임마다 부르는 갱신에서만 나타난다. 글자를 만드는 도중에 바뀌지 않는다.
//
// 수명: FontText::AddFontSource로 붙인 동안 살아 있어야 한다. 붙은 채 부서지면 Fatal이다. 스레드:
// 게임 lane.
//
// 사용 예:
//   auto id = fontText.AddFontSource(source);
//   auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, fontText, id.Value());
//   ...
//   fontText.RemoveFontSource(id.Value());      // source를 부수기 전
class ROCKS_UIFRAMEWORK_API UiFontSource {
public:
    UiFontSource() noexcept = default;
    virtual ~UiFontSource() noexcept;
    UiFontSource(const UiFontSource&) = delete;
    UiFontSource& operator=(const UiFontSource&) = delete;

    virtual Result<void> Acquire(UiAssetKey key) noexcept = 0;
    virtual void Release(UiAssetKey key) noexcept = 0;
    virtual UiFontState Find(UiAssetKey key) const noexcept = 0;
    virtual uint64 Revision() const noexcept = 0;

    // 이 소스를 붙인 FontText 수다(시험·진단).
    uint32 AttachedTextCount() const noexcept {
        return attachedTexts_;
    }

private:
    friend class FontSourceTable;

    uint32 attachedTexts_ = 0;
};

} // namespace rocks::ui
