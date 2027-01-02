#pragma once

#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 객체의 배열에 든 struct 한 줄의 자리다. 번호가 아니라 줄에 적힌 이름으로 가리키므로, 앞의 줄을
// 지우거나 차례를 바꿔도 같은 줄이다(AssetStructEditing).
//
//   // 전신 솔버가 LeftHand 목표에 준 설정
//   const AssetStructPlace place{solver, "settings.goals", "goal", leftHand};
struct AssetStructPlace {
    ObjectHandle object{};
    // 객체에서 잰 배열의 속성 경로와, 줄에서 이름을 적는 칸이다. 정적 문자열이어야 한다.
    StringView list{};
    StringView keyField{};
    // 찾을 이름이다. 같은 이름이 여럿이면 첫 줄이다.
    Name key{};

    friend bool operator==(const AssetStructPlace& left, const AssetStructPlace& right) noexcept {
        return left.object == right.object && left.list == right.list &&
               left.keyField == right.keyField && left.key == right.key;
    }
};

} // namespace rocks::editor
