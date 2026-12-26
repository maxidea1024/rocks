#pragma once

#include <AnimationTools/NameMatch.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NameText.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NamePool;

// 이름을 바꾸지 못하는 까닭이다.
enum class NameRefusal : uint8 {
    // 이름이 될 수 없거나 저장할 수 없는 글이 된다.
    Invalid,
    // 다른 이름이 쓴다.
    Used,
};

// 에셋 하나의 이름들을 한 번에 바꾸는 계획이다(Docs/Design/MeshEditor 17.12절 MX9h1 4). 새 이름은
// 모두 앞 이름에서 정하므로 결과가 고치는 차례에 달려 있지 않다. 대소문자만 다른 이름은 서로 다른
// 이름으로 보고 찾는다: 이벤트는 "Step"과 "step"을 함께 가질 수 있다.
//
// 사용 예:
//   NameReplacePlan plan(allocator);
//   NameReplacePlan::Options options{.match = {.find = "Smile"}, .replace = "Grin"};
//   auto made = plan.Make(names, curveNames, options);
//   curve.name = plan.Resolve(curve.name);  // 커브마다
class ROCKS_ANIMATIONTOOLS_API NameReplacePlan {
public:
    struct Options {
        NameMatch match{};
        StringView replace{};
        // 에셋 안에서 이름이 겹쳐도 되는지다(이벤트처럼 여럿일 수 있거나 부르는 쪽이 합친다).
        bool allowsUsed = false;
        // 바꾸지 않지만 같은 에셋이 쓰는 다른 이름이다. 이 이름으로도 바꾸지 않는다.
        Span<const Name> reserved{};
        // 이름이 되는지 더 볼 것이다. 비면 Name 필드의 규칙만 본다.
        Delegate<bool(StringView)> accepts{};
    };

    struct Change {
        Name from{};
        Name to{};
    };

    struct Refused {
        Name name{};
        NameRefusal reason = NameRefusal::Invalid;
    };

    explicit NameReplacePlan(Allocator& allocator) noexcept;

    // source의 이름 가운데 맞는 것의 새 이름을 정한다. source에 같은 이름이 여러 번 있어도 된다.
    // 앞의 계획은 버린다. 이름이 그대로인 것은 넣지 않는다. 오류: 이름과 할당의 오류(계획은 비어
    // 있다).
    Result<void> Make(NamePool& names, Span<const Name> source, const Options& options) noexcept;

    Span<const Change> Changes() const noexcept {
        return changes_.View();
    }

    Span<const Refused> Refusals() const noexcept {
        return refused_.View();
    }

    // name의 새 이름이다. 바뀌지 않으면 그대로다.
    Name Resolve(Name name) const noexcept;

private:
    Result<void> Build(NamePool& names, Span<const Name> source, const Options& options) noexcept;
    // 다른 이름과 겹치는 것을 뺀다. 빠진 것이 제자리에 남아 또 겹칠 수 있어 그대로일 때까지 본다.
    Result<void> RefuseUsed(Span<const Name> source, Span<const Name> reserved) noexcept;
    Result<void> BuildTargets() noexcept;

    Allocator& allocator_;
    Array<Change> changes_;
    Array<Refused> refused_;
    // 앞 이름의 새 이름이다.
    HashMap<Name, Name, NameTextHash, NameTextEqual> targets_;
};

// source의 이름 가운데 match에 맞는 것을 out 끝에 더한다. 같은 이름은 하나만 더한다. 오류: 이름과
// 할당의 오류.
ROCKS_ANIMATIONTOOLS_API Result<void> CollectMatchingNames(NamePool& names, Span<const Name> source,
                                                           const NameMatch& match,
                                                           Array<Name>& out) noexcept;

} // namespace rocks
