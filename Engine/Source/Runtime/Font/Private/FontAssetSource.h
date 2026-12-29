#pragma once

#include <AssetRuntime/StreamedBulk.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <TextLayout/FontFaceSource.h>

namespace rocks {

class AssetManager;

// sidecar에 든 글꼴 원본을 읽는다(Docs/Design/Font 13.4절). 읽을 때마다 끝날 때까지 기다린다.
// 패키지를 붙잡지 않는다.
class FontAssetSource final : public text::FontFaceSource {
public:
    FontAssetSource(AssetManager& assets, AssetId face, StreamedBulk&& bulk) noexcept
        : assets_(assets), face_(face), bytes_(bulk.Bytes()), bulk_(Move(bulk)) {
    }

    uint64 Bytes() const noexcept override {
        return bytes_;
    }

    text::FontByteRange Block(uint64 offset) const noexcept override;
    Result<void> Read(uint64 offset, Span<uint8> destination) noexcept override;
    void Close() noexcept override;

private:
    AssetManager& assets_;
    AssetId face_;
    uint64 bytes_ = 0;
    // 닫으면 빈다.
    StreamedBulk bulk_;
};

} // namespace rocks
