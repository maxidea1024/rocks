#pragma once

#include <Base/Types.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 자리 표시가 든 타일 파일 이름 하나를 나눈 것이다(Docs/Design/Terrain 7.9.5절). 이름은 빌린다.
//
// 사용 예:
//   const TerrainTileName name = TerrainTileName::Parse("Alps_x<x>_y<y>.png");
//   IntVec2 position;
//   if (name.HasBothAxes() && name.Match("Alps_x3_y1.png", position)) { /* (3, 1) */ }
class TerrainTileName final {
public:
    static TerrainTileName Parse(StringView pattern) noexcept;

    // 자리 표시가 하나라도 있는지다.
    bool IsPattern() const noexcept {
        return hasX_ || hasY_;
    }

    bool HasBothAxes() const noexcept {
        return hasX_ && hasY_;
    }

    // fileName 전체가 이름에 맞으면 0부터 센 자리를 준다. 같은 축의 자리 표시가 여럿이면 값이 모두
    // 같아야 맞는다. 자리가 음수여도 맞는다.
    bool Match(StringView fileName, IntVec2& position) const noexcept;

    // position 타일의 이름을 out에 덧붙인다(까닭에 빠진 파일을 보일 때 쓴다).
    Result<void> AppendName(const IntVec2& position, String& out) const noexcept;

private:
    enum class PartKind : uint8 {
        Literal,
        X,
        Y
    };

    struct Part {
        PartKind kind = PartKind::Literal;
        // `<u>`와 `<v>`는 1부터 센다.
        int32 base = 0;
        StringView literal;
    };

    // 이만큼이면 자리 표시 여덟 개와 그 사이 글자를 담는다. 넘는 자리 표시는 글자로 본다.
    static constexpr usize MaxTokens = 8;
    static constexpr usize MaxParts = MaxTokens * 2 + 1;

    struct Captured {
        bool hasX = false;
        bool hasY = false;
        IntVec2 position;
    };

    bool MatchFrom(usize part, StringView text, Captured captured,
                   IntVec2& position) const noexcept;

    InlineArray<Part, MaxParts> parts_;
    bool hasX_ = false;
    bool hasY_ = false;
};

} // namespace rocks
