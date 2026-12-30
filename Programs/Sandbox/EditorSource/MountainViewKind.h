#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace sandbox::mountain {

// 산맥 장면이 남기는 화면이다(Docs/Design/Terrain 14.7.5절). 값은 화면을 남기는 순서다.
enum class MountainViewKind : rocks::uint8 {
    // 능선 전체와 하늘이다.
    Overview,
    // layer 경계가 보이는 비탈이다.
    Middle,
    // 사람 눈높이의 지면이다.
    Ground,
};

inline constexpr rocks::usize MountainViewCount = 3;

// 로그와 화면 파일의 이름에 쓰는 이름이다.
constexpr rocks::StringView NameOf(MountainViewKind kind) noexcept {
    switch (kind) {
    case MountainViewKind::Overview:
        return "Overview";
    case MountainViewKind::Middle:
        return "Middle";
    case MountainViewKind::Ground:
        return "Ground";
    }

    return "Unknown";
}

} // namespace sandbox::mountain
