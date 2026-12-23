#pragma once

#include <RenderData/RenderIds.h>

namespace rocks::render {

// 쓸 수 없다고 이미 알린 텍스처 목록이다. view마다 다른 텍스처를 써도 텍스처마다 한 번만 알리게
// 한다. Capacity개를 넘으면 가장 오래된 것부터 잊는다(다시 알릴 수 있다). 스레드 안전하지 않다.
//
//   if (reason == nullptr) {
//       reports.Forget(texture);
//   } else if (reports.Report(texture)) {
//       Log::Warning(...);
//   }
class TextureReportSet {
public:
    static constexpr uint32 Capacity = 16;

    // 처음 알리는 텍스처면 적어 두고 참이다. null은 적지 않고 거짓이다.
    bool Report(const RenderTextureRef& texture) noexcept {
        if (texture.IsNull() || Contains(texture)) {
            return false;
        }

        reported_[next_] = texture;
        next_ = (next_ + 1) % Capacity;
        return true;
    }

    // 다시 쓸 수 있게 된 텍스처다. 또 못 쓰게 되면 새로 알린다.
    void Forget(const RenderTextureRef& texture) noexcept {
        for (RenderTextureRef& entry : reported_) {
            if (entry == texture) {
                entry = RenderTextureRef{};
            }
        }
    }

    bool Contains(const RenderTextureRef& texture) const noexcept {
        for (const RenderTextureRef& entry : reported_) {
            if (entry == texture) {
                return true;
            }
        }

        return false;
    }

private:
    RenderTextureRef reported_[Capacity];
    uint32 next_ = 0;
};

} // namespace rocks::render
