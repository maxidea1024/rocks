#pragma once

#include <UiCore/VectorImageResolver.h>

// GraphView 시험의 벡터 그림 resolver 대역이다(창·GPU 없는 시험에서 아이콘 기록을 남긴다). 받은
// 키를 적고 키마다 다른 자리를 돌려주므로 기록 상자의 resource로 키를 가린다.
namespace rocks::editor::test {

class GraphViewTestIconProbe final : public ui::VectorImageResolver {
public:
    // 키가 기록 상자에 남기는 resource다.
    static SlotHandle ResourceOf(ui::VectorImageKey key) noexcept {
        return SlotHandle{static_cast<uint32>(key.hash >> 48) + 1, 1};
    }

    Result<ui::ResolvedVectorImage> Resolve(ui::VectorImageKey key, uint32 width,
                                            uint32 height) noexcept override {
        (void)width;
        (void)height;
        lastKey = key;
        ui::ResolvedVectorImage image;
        image.resource = ResourceOf(key);
        return Result<ui::ResolvedVectorImage>::Success(image);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    ui::VectorImageKey lastKey{};
};

} // namespace rocks::editor::test
