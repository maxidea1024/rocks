#pragma once

#include <AnimationGraph/AnimationSettingsReader.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodePropertyReader.h>

// 속성 배열의 줄마다 이름으로 핀을 내는 노드가 쓴다(IK Rig의 목표, Pose Retarget의 게임 값). 줄의
// 이름은 필드 name에 있다.
namespace rocks::animation_nodes {

// index번째 줄의 이름이다. 핀을 낼 수 없으면 비어 있다: 이름이 비었거나 앞줄과 겹친다(대소문자를
// 가리지 않는다). 핀을 만들 때 쓴다. 오류: 읽기 실패.
inline Result<StringView> ReadPinRowName(nodegraph::NodePropertyList& rows, usize index) noexcept {
    const auto nameOf = [&](usize row) noexcept -> Result<StringView> {
        auto element = rows.Element(row);
        return element ? element.Value().ReadText("name")
                       : Result<StringView>::Failure(element.Error());
    };
    auto name = nameOf(index);
    if (!name) {
        return name;
    }

    for (usize earlier = 0; earlier < index; ++earlier) {
        auto other = nameOf(earlier);
        if (!other) {
            return other;
        }

        if (EqualsIgnoringAsciiCase(other.Value(), name.Value())) {
            return Result<StringView>::Success(StringView{});
        }
    }

    return name;
}

// 줄 하나의 이름이다. before는 먼저 읽은 줄이고 T에는 name이 있다. 설정을 읽을 때 쓴다. 오류:
// 이름이 비었거나 before와 겹치면 InvalidArgument, 읽기 실패.
template <typename T>
Result<Name> ReadRowName(AnimationSettingsReader& row, Span<const T> before) noexcept {
    auto name = row.ReadName("name");
    if (!name) {
        return name;
    }

    if (name.Value().IsNone()) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    for (const T& earlier : before) {
        if (earlier.name == name.Value()) {
            return Result<Name>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return name;
}

} // namespace rocks::animation_nodes
