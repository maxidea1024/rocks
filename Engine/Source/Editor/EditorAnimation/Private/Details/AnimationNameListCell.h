#pragma once

#include "AnimationCells.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// 이름 하나를 찾아서 고르는 칸이다. 본처럼 수가 많은 목록에 쓴다.
struct AnimationNameListCell {
    // 이름을 발급한 pool이다. 칸보다 오래 산다.
    NamePool* names = nullptr;
    // 고를 이름을 out에 더한다. out은 비어 있다. 맞출 때마다 부르므로 목록이 바뀌어도 된다.
    Delegate<Result<void>(Array<Name>&)> list{};
    // 지금 이름이다. None이면 "None"이고, 비어 있으면 고른 것들의 값이 서로 다른 것이다.
    Delegate<Optional<Name>()> read{};
    // 앞의 것과 다른 이름만 온다.
    Delegate<void(Name)> write{};
    // 비어 있으면 늘 켜져 있다.
    Delegate<bool()> enabled{};
    // 참이면 맨 앞에 비우는 "None"이 있다.
    bool allowsNone = false;
};

// 칸을 만들어 cells의 Refresh를 따르게 한다. 펼치면 찾기 칸에 초점이 간다. 목록에 없는 지금 값도
// 맨 앞에 보여서, 메시에 없는 본이 적혀 있는 것을 알 수 있다. 오류: names나 함수가 없음
// InvalidArgument, 이름을 읽지 못함, 부품과 할당의 오류. UI 스레드 전용이다.
//
// 사용 예:
//   return MakeNameListCell(cells, allocator, rowUi,
//                           {.names = &names, .list = ..., .read = ..., .write = ...});
AnimationCells::ElementResult MakeNameListCell(AnimationCells& cells, Allocator& allocator,
                                               const InspectorRowUi& ui,
                                               AnimationNameListCell&& cell) noexcept;

} // namespace rocks::editor
