#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigTextMatch.h>
#include <Core/Text/StringView.h>

// 이름의 글을 다루는 노드가 함께 쓰는 것이다(Docs/Design/ControlRig 9.7, 10.7절).
namespace rocks::rig_nodes {

// 결과의 글을 모으는 자리다. 이름의 한도를 넘으면 한 바이트만 더 담아 두고, 그러면 이름을 만들 때
// LimitExceeded가 된다.
class RigNameText {
public:
    void Append(StringView text) noexcept;

    StringView View() const noexcept {
        return StringView(bytes_, size_);
    }

private:
    char bytes_[RigNodeContext::MaxNameBytes + 1];
    usize size_ = 0;
};

// name에서 old를 replacement로 바꾼 글을 out에 더한다. 대소문자는 구별하지 않는다. 거짓이면 바꿀
// 것이 없었고 out은 그대로다.
bool ReplaceNameText(StringView name, StringView old, StringView replacement, RigTextMatch match,
                     RigNameText& out) noexcept;

// text가 pattern과 맞는지다. *는 아무 글이나, ?는 글자 하나다. 둘 다 없으면 pattern이 든 글이면
// 맞는다. 빈 pattern은 모두와 맞는다. 대소문자는 구별하지 않는다.
bool MatchesNamePattern(StringView text, StringView pattern) noexcept;

// MatchesNamePattern이 *나 ?로 이름 전체를 견주는지다. 그러면 글의 길이만큼 더 걸린다.
bool IsNameWildcard(StringView pattern) noexcept;

} // namespace rocks::rig_nodes
