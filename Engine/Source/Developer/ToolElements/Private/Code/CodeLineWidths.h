#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <ToolElements/Code/CodeChange.h>

namespace rocks::ui {

class CodeDocument;

// 줄마다의 칸 수와 그 최댓값이다(가로 스크롤 범위 — Docs/Design/UiToolkit 53.13.4절). 편집하면
// 바뀐 줄만 다시 센다. 가장 긴 줄이 짧아졌을 때만 센 값들을 훑어 최댓값을 다시 찾는다.
class CodeLineWidths {
public:
    CodeLineWidths(Allocator& allocator, const CodeDocument& document) noexcept;

    void SetTabWidth(uint32 tabWidth) noexcept;
    // 할당에 실패하거나 옮길 것이 많이 쌓이면 다음 Update가 처음부터 다시 센다.
    void OnChanged(const CodeChange& change) noexcept;
    // 밀린 일을 끝낸다. 오류(할당 실패)면 Longest는 전 값이다.
    Result<void> Update() noexcept;
    usize Longest() const noexcept;

private:
    Allocator& allocator_;
    const CodeDocument& document_;
    Array<uint32> cells_;
    usize longest_ = 0;
    // 마지막 Update 뒤 줄 수가 바뀐 편집이 옮긴 원소 수다.
    usize moved_ = 0;
    uint32 tabWidth_ = 1;
    bool recount_ = true;
    bool findLongest_ = true;
};

} // namespace rocks::ui
