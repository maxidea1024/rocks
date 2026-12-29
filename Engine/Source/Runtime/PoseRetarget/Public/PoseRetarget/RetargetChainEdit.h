#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetChainRows.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks {

class NamePool;

// 에셋의 편집 함수(PoseRetargetEdit.h)가 step의 사슬을 고칠 때 쓰는 것이다. 정의는 사슬을 적는 칸을
// 모두 여기에 준다(RetargetStepDefinition::EditChains). 하는 일은 둘 가운데 하나다.
//   - 채우기: 목록을 대상 rig의 사슬에 맞춘다.
//   - 이름 바꾸기: rig에서 이름이 바뀐 사슬을 새 이름으로 적는다.
//
//   Result<void> EditChains(RetargetChainEdit& edit) noexcept override {
//       edit.Chain(settings.leadChain);
//       return edit.Rows(settings.chains, RetargetChainRows::WithGoal);
//   }
class ROCKS_POSERETARGET_API RetargetChainEdit {
public:
    // 목록마다 있어야 하는 대상 사슬이다. 차례는 rig의 차례다.
    struct Fill {
        Span<const Name> all;
        Span<const Name> withGoal;
        Span<const Name> mappedWithGoal;
        // 본 이름을 채울 때 쓴다. 없으면 Intern이 실패한다.
        NamePool* names = nullptr;
        // 방금 더한 step인지다.
        bool isNewStep = false;
    };

    // side의 rig에서 from이던 사슬이 to가 되었다.
    struct Rename {
        RetargetSide side = RetargetSide::Target;
        Name from;
        Name to;
    };

    // 이름의 목록과 names는 이 객체보다 오래 살아야 한다.
    explicit RetargetChainEdit(const Fill& fill) noexcept : fill_(fill), isFilling_(true) {
    }

    explicit RetargetChainEdit(const Rename& rename) noexcept : rename_(rename) {
    }

    // 방금 더한 step을 채우는지다. 목록이 아닌 칸의 기본값은 이때만 넣는다. 나중에 비운 칸은
    // 일부러 비운 것이다.
    bool IsNewStep() const noexcept {
        return isFilling_ && fill_.isNewStep;
    }

    // 사슬 하나를 적는 칸이다. 채울 때는 그대로 둔다.
    void Chain(Name& chain, RetargetSide side = RetargetSide::Target) const noexcept {
        if (!isFilling_ && side == rename_.side && chain == rename_.from) {
            chain = rename_.to;
        }
    }

    // 사슬마다 한 줄인 목록이다. 줄에는 대상 사슬의 이름인 chain이 있어야 한다. 채울 때는 rows에
    // 맞는 사슬 가운데 없는 것을 기본값으로 끝에 더하고, 맞지 않는 줄과 앞의 것과 겹친 줄을 지운다.
    // 있던 줄의 차례와 값은 지킨다. 맞는 사슬이 하나도 없으면 그대로 둔다. rig를 잠시 비워도 설정을
    // 잃지 않는다. 오류: OutOfMemory. 그때 list는 바뀌지 않는다.
    template <class T>
    Result<void> Rows(Array<T>& list, RetargetChainRows rows) const noexcept {
        if (!isFilling_) {
            RenameRows(list, &T::chain);
            return Result<void>::Success();
        }

        return FillRows(list, Wanted(rows));
    }

    // 사슬마다 한 줄이지만 채우지 않는 목록이다. chain은 대상 사슬의 이름을 적는 멤버다. 이름을
    // 바꿀 때 새 이름의 줄이 이미 있으면 그 줄을 지운다. 전에 지운 사슬이 남긴 것이라, 두면 이름을
    // 바꾼 줄이 뒤로 밀려 쓰이지 않는다. 채울 때는 그대로 둔다.
    //
    //   edit.RenameRows(settings.toes, &FloorToeSettings::chain);
    template <class T>
    void RenameRows(Array<T>& list, Name T::* chain) const noexcept {
        if (isFilling_ || rename_.side != RetargetSide::Target || rename_.from == rename_.to) {
            // 대소문자만 바꾸는 것도 여기에 든다. 지울 줄은 없고 글자만 바꾼다.
            for (T& row : list) {
                Chain(row.*chain);
            }

            return;
        }

        bool isRenamed = false;
        for (const T& row : list) {
            isRenamed = isRenamed || row.*chain == rename_.from;
        }

        for (usize index = list.Size(); isRenamed && index-- > 0;) {
            if (list[index].*chain == rename_.to) {
                (void)list.TryRemoveAt(index);
            } else {
                Chain(list[index].*chain);
            }
        }
    }

    // 채우기에서 본 이름 같은 글자를 이름으로 만든다. 오류: NotReady(이름 저장소가 없음), 이름
    // 저장소의 것.
    Result<Name> Intern(StringView text) const noexcept;

private:
    template <class T>
    static T MakeRow(Allocator& allocator) noexcept {
        if constexpr (requires { T(allocator); }) {
            return T(allocator);
        } else {
            return T{};
        }
    }

    template <class T>
    static bool HasRow(const Array<T>& list, Name chain) noexcept {
        for (const T& row : list) {
            if (row.chain == chain) {
                return true;
            }
        }

        return false;
    }

    template <class T>
    static Result<void> FillRows(Array<T>& list, Span<const Name> wanted) noexcept {
        if (wanted.IsEmpty()) {
            return Result<void>::Success();
        }

        // 자리를 먼저 잡아 두면 줄을 옮기기 시작한 뒤에는 실패하지 않는다.
        Array<T> next(list.GetAllocator());
        if (auto reserved = next.TryReserve(list.Size() + wanted.Size()); !reserved) {
            return reserved;
        }

        for (T& row : list) {
            if (HasName(wanted, row.chain) && !HasRow(next, row.chain)) {
                if (auto moved = next.TryPushBack(Move(row)); !moved) {
                    return moved;
                }
            }
        }

        for (const Name chain : wanted) {
            if (HasRow(next, chain)) {
                continue;
            }

            T row = MakeRow<T>(list.GetAllocator());
            row.chain = chain;
            if (auto added = next.TryPushBack(Move(row)); !added) {
                return added;
            }
        }

        list = Move(next);
        return Result<void>::Success();
    }

    static bool HasName(Span<const Name> names, Name name) noexcept;
    Span<const Name> Wanted(RetargetChainRows rows) const noexcept;

    Fill fill_;
    Rename rename_;
    bool isFilling_ = false;
};

} // namespace rocks
