#pragma once

#include <World/Lights/RenderLightScene.h>

namespace component_edit_test_support {

using namespace rocks;

// 넣고 뺀 항목(광원·안개·하늘·구름·볼륨) 수와 값 dirty 수를 세는 렌더 장면이다.
class CountingLightScene final : public RenderLightScene {
public:
    Result<SlotHandle> AddLight(ObjectHandle) noexcept override {
        ++added;
        return Result<SlotHandle>::Success(SlotHandle{added, 1});
    }

    void RemoveLight(SlotHandle) noexcept override {
        ++removed;
    }

    void MarkLightTransformDirty(SlotHandle) noexcept override {
    }

    void MarkLightValuesDirty(SlotHandle) noexcept override {
        ++dirty;
    }

    void RefreshReflectionCapture(SlotHandle, bool, bool) noexcept override {
    }

    uint32 added = 0;
    uint32 removed = 0;
    uint32 dirty = 0;
};

} // namespace component_edit_test_support
