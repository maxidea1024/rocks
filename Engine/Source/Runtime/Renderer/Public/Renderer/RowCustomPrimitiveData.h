#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderCustomPrimitiveDataUpdate.h>

// 장면 행 하나의 custom primitive data다(Docs/Design/Renderer 58.2·58.4절). 지금 값과 이전 프레임의
// 값을 가진다. 이전 값은 정점을 미는 머티리얼의 velocity가 쓴다.
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

class ROCKS_RENDERER_API RowCustomPrimitiveData {
public:
    // 처음 값이나 이어지지 않는 값을 넣는다. 이전 값도 같다. frame 동안 오는 갱신도 이전 값을
    // 남기지 않는다.
    void Reset(Span<const float> values, uint64 frame) noexcept;

    // 값을 바꾼다. 그 프레임의 첫 변경이면 지금 값이 이전 값이 된다. 달라진 것이 없으면
    // 거짓이다(뒤의 0은 없는 값과 같다).
    bool Update(Span<const float> values, uint64 frame) noexcept;

    // 이어지지 않는 이동이다. 이전 값을 지금 값으로 두고, frame 동안 오는 갱신도 그렇게 한다.
    void DropMotion(uint64 frame) noexcept;

    // frame에 바뀌지 않았고 이전 값이 아직 다르면 지금 값에 맞추고 참이다.
    bool Settle(uint64 frame) noexcept;

    Span<const float> Current() const noexcept {
        return Span<const float>(current_.values, current_.count);
    }

    Span<const float> Previous() const noexcept {
        return Span<const float>(previous_.values, previous_.count);
    }

    // 지금 값과 이전 값이 모두 없는가다.
    bool IsEmpty() const noexcept {
        return current_.count == 0 && previous_.count == 0;
    }

    // 지금 값의 해시다. 값이 없으면 0이다. 값으로 그린 그림(가상 텍스처, voxel)을 다시 만들지
    // 정한다.
    uint64 Hash() const noexcept {
        return hash_;
    }

    // frame에 처음 바뀐 행인가다(Update가 참을 준 뒤에만 뜻이 있다).
    uint64 ChangeFrame() const noexcept {
        return changeFrame_;
    }

private:
    // 뒤의 0은 count에 넣지 않는다.
    struct Values {
        float values[RenderMaxCustomPrimitiveData] = {};
        uint32 count = 0;

        static Values From(Span<const float> source) noexcept;
        bool operator==(const Values& other) const noexcept;
    };

    void SetCurrent(const Values& values) noexcept;

    Values current_;
    Values previous_;
    uint64 hash_ = 0;
    // 값이 달라진 마지막 프레임이다.
    uint64 changeFrame_ = 0;
    // 이어지지 않는 값이 온 마지막 프레임이다.
    uint64 resetFrame_ = 0;
};

} // namespace rocks::render
