#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Ignis/LightBakePreviewObject.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::editor {

// 굽는 물체 가운데 화면에 크게 보이는 것을 골라 먼저 굽게 한다(Docs/Design/Ignis 14.20.8절).
// 가려진 것은 가리지 않는다. 물체가 많으면 여러 프레임에 나눠 훑는다.
//
// 예(셸의 프레임마다):
//   if (priority.Update(session.PreviewObjects(), camera) &&
//       !session.SetPreviewPriority(priority.Keys())) {
//       priority.Reset();   // 다음 프레임에 다시 고른다
//   }
//
// 스레드: UI 스레드 전용이다.
class ShellPreviewPriority {
public:
    static constexpr usize MaximumObjects = 256;
    // Update 하나가 훑는 물체 수다.
    static constexpr usize ObjectsPerUpdate = 10000;

    explicit ShellPreviewPriority(Allocator& allocator) noexcept;

    // 앞에 고른 것을 잊는다. 새 굽기를 시작할 때 부른다.
    void Reset() noexcept;

    // 물체를 훑는다. 다 훑어 고른 것이 앞과 다르거나 Reset한 뒤 처음이면 참이고 Keys가 새
    // 목록이다. objects는 Reset하기
    // 전까지 같은 것이어야 한다. 훑는 동안 카메라가 움직여도 시작할 때의 카메라로 마친다. 메모리가
    // 모자라거나 카메라의 값이 잘못되었으면 거짓이다.
    bool Update(Span<const LightBakePreviewObject> objects,
                const render::ViewDesc& camera) noexcept;

    // 고른 물체다. 크게 보이는 것부터다.
    Span<const LightBakeKey> Keys() const noexcept {
        return keys_.View();
    }

private:
    // 물체를 고르는 카메라다.
    struct Eye {
        bool operator==(const Eye& other) const noexcept;

        // 카메라에서 본 상대 좌표다.
        ConvexVolume<double> frustum;
        Vec3d location;
        bool isPerspective = true;
    };

    struct Candidate {
        double size = 0.0;
        uint32 index = 0;
    };

    // 화면 크기에 비례하는 값이다. 보이지 않으면 음수다.
    double SizeOnScreen(const Box<double>& bounds) const noexcept;
    // 큰 것 MaximumObjects개만 순서대로 남긴다.
    void KeepLargest() noexcept;
    // 고른 것을 keys_에 옮긴다. 앞과 다르면 참이다.
    bool TakeKeys(Span<const LightBakePreviewObject> objects) noexcept;

    Eye eye_;
    Array<Candidate> candidates_;
    Array<LightBakeKey> keys_;
    // 다음에 훑을 물체다. 0이면 새로 시작한다.
    usize next_ = 0;
    // eye_로 다 훑었다.
    bool hasScanned_ = false;
    // Reset한 뒤 고른 것을 알렸다. 빈 목록도 알린다.
    bool hasReported_ = false;
};

} // namespace rocks::editor
