#pragma once

#include <Base/Guid.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 단계가 자리에 무엇을 하는지다.
enum class StepClaimKind : uint8 {
    // 객체의 필드 하나를 쓴다.
    Write,
    // 객체를 만들거나 없앤다. 그 객체의 모든 것과 겹친다.
    Exists,
    // 객체가 있어야 한다(가리키거나 거기에 붙인다). 객체를 만들거나 없애는 단계와만 겹친다.
    Use,
    // 그 객체 안에 만들거나 거기서 없앤다(Component의 Actor). 겹치는 때는 Use와 같다.
    Inside
};

// 기록된 단계 하나가 건드리는 자리다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.16절 4).
// 고른 거래를 거꾸로 쓸 때 뒤에 남는 거래와 부딪히는지를 값이 아니라 이 자리로 본다.
struct StepClaim {
    ObjectHandle object{};
    // Write의 최상위 필드다. 다른 종류에서는 0이다.
    Guid field{};
    StepClaimKind kind = StepClaimKind::Write;
    // Write인 field가 이 단계가 만들거나 지우는 객체를 담는 목록이다. 만들기를 남기면 이 필드의
    // 고른 편집도 남긴다. 부착 자리처럼 만들지 않은 객체의 것에는 켜지 않는다.
    bool holdsObjects = false;
};

// 부착 자리(부모, socket, 자식 순서)를 나타내는 열쇠다. 리플렉션 필드가 아니라 겹침을 볼 때만 쓴다.
inline constexpr Guid AttachmentClaimField{0x526f636b73417474ull, 0x6163686d656e7401ull};
// Actor의 루트 지정을 나타내는 열쇠다.
inline constexpr Guid RootClaimField{0x526f636b73526f6full, 0x74436f6d706f6e01ull};

// 두 자리를 앞뒤로 바꿀 수 없는지다.
constexpr bool ClaimsCollide(const StepClaim& left, const StepClaim& right) noexcept {
    if (left.object != right.object) {
        return false;
    }

    if (left.kind == StepClaimKind::Exists || right.kind == StepClaimKind::Exists) {
        return true;
    }

    return left.kind == StepClaimKind::Write && right.kind == StepClaimKind::Write &&
           left.field == right.field;
}

// 단계의 자리를 하나씩 받는다(StructuralStep::VisitClaims).
class StepClaimVisitor {
public:
    virtual void Visit(const StepClaim& claim) noexcept = 0;

protected:
    ~StepClaimVisitor() = default;
};

} // namespace rocks::editor
