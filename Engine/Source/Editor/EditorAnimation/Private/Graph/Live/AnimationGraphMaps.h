#pragma once

#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 그래프 창이 컴파일한 프로그램들의 대응표다(Docs/Design/AnimationGraph 26.2절). 고치는 동안 미리
// 보기와 게임은 앞의 프로그램을 재생하므로, 도는 프로그램의 해시로 그때의 표를 찾는다. 적용한 것
// 하나와, 그것을 뺀 최근 MaxRecent개를 둔다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)maps.Add(checker.Map());                  // 검사가 성공할 때마다
//   maps.SetApplied(checker.Map().program);         // 적용한 때
//   if (const auto* known = maps.Find(data.programHash)) { ... known->map ... }
class AnimationGraphMaps final {
public:
    static constexpr usize MaxRecent = 8;

    struct Known {
        explicit Known(Allocator& allocator) noexcept : map(allocator) {
        }

        AnimationGraphSourceMap map;
        // 표를 넣을 때마다 다른 번호다. 0은 없다. 해시가 같은 표를 바꿔도 달라진다.
        uint64 version = 0;
    };

    explicit AnimationGraphMaps(Allocator& allocator) noexcept
        : allocator_(allocator), known_(allocator) {
    }

    AnimationGraphMaps(const AnimationGraphMaps&) = delete;
    AnimationGraphMaps& operator=(const AnimationGraphMaps&) = delete;

    // map을 복사해 가장 최근의 것으로 둔다. 해시가 같은 것이 있으면 바꾼다. 노드의 id만 다른 문서는
    // 프로그램이 같을 수 있고, 화면에 있는 것은 새 id다. 해시가 0이면 할 일이 없다. 오류: 할당
    // 실패(목록은 그대로다).
    Result<void> Add(const AnimationGraphSourceMap& map) noexcept;

    // 적용한 프로그램이다. 목록에 없어도 기억한다.
    void SetApplied(const ContentHash& program) noexcept;

    // 없으면 null이다. 다음 Add, SetApplied, Clear까지 유효하다.
    const Known* Find(const ContentHash& program) const noexcept;

    // 마지막으로 넣은 표의 번호다. 넣은 적이 없으면 0이다.
    uint64 LastVersion() const noexcept {
        return lastVersion_;
    }

    void Clear() noexcept;

private:
    usize IndexOf(const ContentHash& program) const noexcept;
    // 적용한 것을 뺀 수가 MaxRecent를 넘으면 오래된 것부터 뺀다.
    void Trim() noexcept;

    Allocator& allocator_;
    // 뒤의 것이 최근이다.
    Array<Known> known_;
    ContentHash applied_{};
    uint64 lastVersion_ = 0;
};

} // namespace rocks::editor
