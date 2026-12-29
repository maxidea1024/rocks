#pragma once

#include <AssetRuntime/StreamedBulk.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <TextLayout/FontFaceSource.h>

namespace rocks {

class AssetManager;

// sidecar에 든 글꼴 원본을 읽는다(Docs/Design/Font 13.4·13.5절). Read는 끝날 때까지 기다리고
// BeginRead는 기다리지 않는다. 패키지를 붙잡지 않는다.
class FontAssetSource final : public text::FontFaceSource {
public:
    FontAssetSource(Allocator& allocator, AssetManager& assets, AssetId face,
                    StreamedBulk&& bulk) noexcept
        : allocator_(allocator), assets_(assets), face_(face), bytes_(bulk.Bytes()),
          bulk_(Move(bulk)), reads_(allocator) {
    }

    uint64 Bytes() const noexcept override {
        return bytes_;
    }

    text::FontByteRange Block(uint64 offset) const noexcept override;
    Result<void> Read(uint64 offset, Span<uint8> destination) noexcept override;
    Result<void> BeginRead(uint64 offset, Span<uint8> destination, text::FontReadDone done,
                           void* context) noexcept override;
    void Close() noexcept override;

private:
    // 진행 중인 읽기 하나다. 주소가 callback의 문맥이라 옮기지 않는다.
    struct PendingRead {
        static void OnRead(void* context, const BulkReadResult& result) noexcept;

        text::FontReadDone done = nullptr;
        void* context = nullptr;
        BulkReadHandle handle;
        // callback이 이 객체를 다 썼으면 1이다.
        uint32 finished = 0;
    };

    Allocator& allocator_;
    AssetManager& assets_;
    AssetId face_;
    uint64 bytes_ = 0;
    // 닫으면 빈다.
    StreamedBulk bulk_;
    Array<UniquePtr<PendingRead>> reads_;
};

} // namespace rocks
