#pragma once

#include <Animation/Blend/AnimationBlendSample.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class StringBuilderBase;

} // namespace rocks

// 클립보드로 옮기는 표본의 글이다(Docs/Design/AnimationBlend 10.6.1절).
namespace rocks::editor {

// 글로 옮긴 표본이다. value의 clip과 position은 쓰지 않는다. 자리는 붙이는 곳이 정한다.
struct AnimationBlendCopiedSample {
    AssetId clip{};
    AnimationBlendSample value{};
};

// sample을 `rocksAnimationBlendSample` 판 번호로 시작하는 JSON으로 쓴다. 오류: 유한하지 않은 값
// InvalidArgument, 할당 실패.
Result<void> WriteAnimationBlendSampleText(const AnimationBlendCopiedSample& sample,
                                           StringBuilderBase& out) noexcept;

// text가 위 글로 보이는지다. 시작만 보므로 메뉴를 그릴 때마다 불러도 된다.
bool IsAnimationBlendSampleText(StringView text) noexcept;

// 글을 읽는다. 값의 규칙(배율, 시간)은 보지 않는다. 붙일 때 초안이 본다. 오류: 글이 아니거나
// 빠진 칸이 있음 CorruptData, 다른 판 Unsupported, 할당 실패.
//
// 사용 예:
//   auto copied = ReadAnimationBlendSampleText(text, allocator);
Result<AnimationBlendCopiedSample> ReadAnimationBlendSampleText(StringView text,
                                                                Allocator& allocator) noexcept;

} // namespace rocks::editor
