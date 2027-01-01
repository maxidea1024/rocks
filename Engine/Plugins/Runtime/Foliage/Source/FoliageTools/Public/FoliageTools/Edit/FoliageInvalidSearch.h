#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>

namespace rocks {

class FoliagePaintType;
class World;

// 바닥을 잃은 식생을 찾는다(Docs/Design/Foliage 11.5절 — UE Foliage 모드의 Invalid). 바닥을
// 기억하는 종류는 바닥이 없거나, 바닥을 찾을 수 없거나, 식생의 위쪽 축으로
// foliage.off_ground_threshold(cm) 안에서 그 바닥에 닿지 않으면 틀린 것이다. 바닥을 기억하지 않는
// 종류(attachToBase가 꺼진 Actor 타입)는 바닥이 남아 있으면 틀린 것이다.
//
// 식생이 많을 수 있으므로 나눠서 한다. 도중에 버려도 된다.
//
// 사용 예:
//   auto search = FoliageInvalidSearch::Begin(world);
//   // 프레임마다
//   auto isDone = search.Value().Step(types, 4096);
//   if (isDone && isDone.Value()) { Select(search.Value().Found()); }
//
// 바닥을 고친 뒤에는 새로 시작한다. 도중에 바닥을 옮기면 앞에서 본 것은 옛 바닥의 답이다.
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageInvalidSearch {
public:
    // 지금 등록된 칸을 대상으로 잡는다. 오류: World에 식생이 없음 DependencyFailed, 할당 실패.
    static Result<FoliageInvalidSearch> Begin(World& world) noexcept;

    FoliageInvalidSearch(FoliageInvalidSearch&& other) noexcept;
    FoliageInvalidSearch& operator=(FoliageInvalidSearch&&) = delete;
    FoliageInvalidSearch(const FoliageInvalidSearch&) = delete;
    FoliageInvalidSearch& operator=(const FoliageInvalidSearch&) = delete;
    ~FoliageInvalidSearch() noexcept;

    // types의 식생을 most개까지 더 본다. 다 봤으면 참이다. 다른 종류의 식생은 세지 않고 지나간다.
    // 부를 때마다 같은 종류를 준다. 오류: most가 0 InvalidArgument, 할당 실패.
    Result<bool> Step(Span<const FoliagePaintType* const> types, usize most) noexcept;

    // 지금까지 본 식생의 수다. 진행을 보일 때 쓴다.
    usize Checked() const noexcept;

    // 지금까지 찾은 틀린 식생이다.
    Span<const FoliageInstanceKey> Found() const noexcept;

    // 광선이 닿지 않는데 바닥 메시의 정점을 읽을 수 없어 판정하지 못한 수다. 틀린 것에 넣지 않는다.
    usize Undecided() const noexcept;

private:
    struct State;

    explicit FoliageInvalidSearch(UniquePtr<State>&& state) noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
