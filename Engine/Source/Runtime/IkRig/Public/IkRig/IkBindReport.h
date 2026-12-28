#pragma once

#include <Core/Text/Name.h>
#include <IkRig/IkBindIssue.h>

namespace rocks {

// 솔버가 쉬는 까닭과 그 본이나 목표의 이름이다. 이름이 없는 까닭이면 name이 비어 있다.
struct IkBindReport {
    IkBindIssue issue = IkBindIssue::None;
    Name name;
};

} // namespace rocks
