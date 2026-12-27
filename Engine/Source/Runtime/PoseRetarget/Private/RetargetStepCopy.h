#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <PoseRetarget/RetargetDrivenFieldList.h>
#include <PoseRetarget/RetargetGameValueInfo.h>
#include <PoseRetarget/RetargetOverride.h>
#include <PoseRetarget/RetargetStepDrivers.h>

namespace rocks::reflection_text {

struct TextPath;

} // namespace rocks::reflection_text

namespace rocks {

class ObjectRegistry;

// 프로필의 값을 써 넣을 step 정의의 사본이다(Docs/Design/PoseRetarget 5.2절 RTD21). 공개하지 않는
// 객체라 에셋에 보이지 않고, 이 객체와 함께 사라진다. 있는 동안 Registry는 Collect를 하지 않는다.
class RetargetStepCopy {
public:
    // 값을 쓰지 못한 까닭이다.
    enum class Problem : uint8 {
        None,
        // settings.chains에 그 사슬의 줄이 없다.
        UnknownChain,
        // 정의에 없는 칸이다.
        UnknownField,
        // 바꿀 수 없는 칸이다.
        LockedField,
        // 그 칸의 값으로 읽지 못하거나, 구조체의 검증 hook이 거절했다.
        InvalidValue,
        // 매 프레임 바꿀 수 없는 칸이다.
        UndrivableField,
        // 커브를 이을 수 없는 칸이다.
        MismatchedCurve,
        // 에셋의 목록에 없는 게임 값이다.
        UnknownGameValue,
        // 칸이 받지 않는 종류의 게임 값이다.
        MismatchedGameValue,
    };

    // gameValues는 에셋의 목록이고, 이 객체보다 오래 살아야 한다.
    RetargetStepCopy(ObjectRegistry& assets, const ObjectAccessContext& access,
                     Span<const RetargetGameValueInfo> gameValues, Allocator& allocator) noexcept
        : transaction_(assets, access), allocator_(allocator), gameValues_(gameValues),
          drivers_(allocator) {
    }

    // asset 안에 step의 사본을 만든다. 한 번만 부른다. 참조는 같은 객체를 가리킨다. drivable은
    // 정의의 DrivenFields다. 오류: step을 읽지 못함, step이 지운 객체를 가리킴, OutOfMemory.
    Result<void> Make(ObjectHandle asset, ObjectHandle step,
                      const RetargetDrivenFieldList& drivable) noexcept;

    // 값을 쓰고, 커브나 게임 값에 이은 칸이면 Drivers에 담는다. 까닭이 None이 아니면 아무것도
    // 바꾸지 않는다. 오류: OutOfMemory 같은 이어 갈 수 없는 실패. 그 뒤에는 사본을 쓰지 않는다.
    Result<Problem> Apply(const RetargetOverride& change) noexcept;

    // 지금까지 이은 칸이다. isEnabled(읽을 값이 없을 때의 것)는 부르는 쪽이 채운다.
    RetargetStepDrivers& Drivers() noexcept {
        return drivers_;
    }

    template <class T>
    Result<T*> Get() noexcept {
        return transaction_.Get<T>(copy_);
    }

private:
    // 칸 하나의 이름이다. 한 칸을 다르게 적어도 같다.
    struct Place {
        explicit Place(Allocator& allocator) noexcept : field(allocator) {
        }

        // RetargetDrivenField의 것과 같다.
        Name chain;
        String field;
        // settings.chains의 줄에 있는 칸이다.
        bool isRow = false;
        // 거짓이면 step이 읽지 않는 줄이다: 사슬을 비웠거나, 앞의 줄과 사슬이 같다.
        bool isRead = true;
    };

    // path를 푼다. 없는 칸이면 거짓이다.
    Result<bool> Resolve(StringView path, reflection_text::TextPath& out) noexcept;
    Result<Problem> Write(const reflection_text::TextPath& found, StringView path,
                          StringView value) noexcept;
    // 없는 줄이면 거짓이다.
    Result<bool> Locate(const reflection_text::TextPath& found, Place& out) noexcept;
    // change의 커브와 게임 값을 이 칸에 이을 수 있는지 본다. kind는 칸이 받는 종류다.
    Result<Problem> CheckSource(const RetargetOverride& change,
                                const reflection_text::TextPath& found, const Place& place,
                                RetargetGameValueKind& kind) noexcept;
    // 매 프레임 바꿀 수 있는 칸인지다.
    Result<bool> IsDrivable(const Place& place, const reflection_text::TextPath& found) noexcept;
    Result<void> AddDrivers(const RetargetOverride& change, const Place& place,
                            RetargetGameValueKind kind) noexcept;
    // 앞에서 이은 것을 지운다. component는 place의 칸 뒤에 붙는 성분이다. 예: .x.
    Result<void> RemoveDriver(const Place& place, StringView component) noexcept;
    // index번째 줄의 사슬이다. 없는 줄이면 비어 있다.
    Result<Optional<Name>> RowChain(usize index) noexcept;
    // 줄의 수다. 사슬의 목록이 없는 step이면 0이다.
    Result<usize> RowCount() noexcept;
    // chain의 줄의 번호다. 없으면 IndexNone이다.
    Result<usize> FindRow(Name chain) noexcept;

    ConstructionContext transaction_;
    Allocator& allocator_;
    TypeLease type_;
    ObjectHandle copy_;
    RetargetDrivenFieldList drivable_;
    Span<const RetargetGameValueInfo> gameValues_;
    RetargetStepDrivers drivers_;
};

} // namespace rocks
