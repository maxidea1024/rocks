#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::render {

// 한 그래프 안 머티리얼 텍스처 import도 handle마다 한 번이다.
struct ImportedTexture {
    RenderHandle handle;
    GraphTexture texture;
    // 장치 텍스처의 차원·표본 수·형식이다(머티리얼 자리가 처음 볼 때 한 번 읽는다).
    graphics::TextureViewInfo view;
    bool viewKnown = false;
};

// 그래프 하나에 들인 머티리얼 텍스처의 목록이다. 그리기마다 slot마다 찾으므로 handle로 바로
// 찾는다(Docs/Design/Renderer 59.4절). 줄은 들인 순서이고 그래프가 끝날 때까지 지우지 않는다.
class ImportedTextures final {
public:
    explicit ImportedTextures(Allocator& allocator) noexcept : rows_(allocator), index_(allocator) {
    }

    // handle의 줄이다. 아직 들이지 않았으면 null이다. 가리키는 곳은 다음 Add까지 유효하다.
    ImportedTexture* Find(RenderHandle handle) noexcept {
        const uint32* const row = index_.Find(handle);
        return row != nullptr ? &rows_[*row] : nullptr;
    }

    // Find로 찾지 못한 것을 넣는다. 메모리가 모자라면 OutOfMemory이고 목록은 그대로다.
    Result<ImportedTexture*> Add(const ImportedTexture& row) noexcept {
        if (!rows_.TryEnsureCapacity(rows_.Size() + 1) ||
            !index_.Insert(row.handle, static_cast<uint32>(rows_.Size()))) {
            return Result<ImportedTexture*>::Failure(ErrorCode::OutOfMemory);
        }

        (void)rows_.TryPushBack(row);
        return Result<ImportedTexture*>::Success(&rows_[rows_.Size() - 1]);
    }

    usize Size() const noexcept {
        return rows_.Size();
    }

    const ImportedTexture& operator[](usize index) const noexcept {
        return rows_[index];
    }

private:
    struct HandleHash {
        uint64 operator()(const RenderHandle& handle) const noexcept {
            return HashCombine(MixHash(handle.slot.index), handle.slot.generation);
        }
    };

    Array<ImportedTexture> rows_;
    HashMap<RenderHandle, uint32, HandleHash> index_;
};

} // namespace rocks::render
