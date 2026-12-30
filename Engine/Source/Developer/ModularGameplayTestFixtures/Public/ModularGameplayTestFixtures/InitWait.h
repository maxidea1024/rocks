#pragma once

#include <Core/Text/Name.h>
#include <Tags/TagId.h>

namespace rocks::modular_gameplay_fixture {

// 시험 참여자가 desired로 넘어가기 전에 feature가 required에 이르기를 기다린다.
struct InitWait {
    tags::TagId desired;
    Name feature;
    tags::TagId required;
};

} // namespace rocks::modular_gameplay_fixture
