#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace editor {

class EditorWorldServices;

} // namespace editor

class TerrainPatchTargets;

// 텍스처 패치가 읽는 텍스처를 에셋에서 푼다(Docs/Design/Terrain 15.5절). 푼 값은 CacheBytes까지
// 쥐고, 넘으면 오래 쓰지 않은 것부터 놓는다. 텍스처의 내용이 바뀌면 다시 푼다. 풀지 못한 것도
// 기억해, 내용이나 에셋이 바뀔 때까지 다시 풀지 않는다. 알리는 것은 에셋이 바뀌거나 풀릴 때까지
// 까닭마다 한 번이다.
//
// 사용 예(지형 편집 World 서비스):
//   TerrainEditorPatchImages images(services);
//   subsystem->SetPatchImages(&images);
//   ...
//   images.PackagesChanged();        // 에셋이 바뀌었다: 패치를 다시 견준다
//   subsystem->SetPatchImages(nullptr);
//
// 회색 텍스처는 세 색 channel이 같고, alpha가 없는 형식의 alpha는 1이고, 유한하지 않은 값은
// 0이다. 오류는 TerrainPatchImageSource에 적은 것이다. PackedHeight는 RGBA8 텍스처에서만 읽는다
// (아니면 Unsupported).
//
// render target은 SetTargets로 넘겨받은 것이 GPU에서 읽어 온다(17.10절). 없으면 Unsupported다.
//
// 수명: services를 빌린다. 게임 스레드 전용이고, 서비스 목록이 에셋을 열 수 있는 자리에서 부른다.
class ROCKS_TERRAINEDITOR_API TerrainEditorPatchImages final : public TerrainPatchImageSource {
public:
    // 푼 값을 쥐는 한도다(4096 × 4096 channel 넷).
    static constexpr usize CacheBytes = usize{256} << 20;

    explicit TerrainEditorPatchImages(editor::EditorWorldServices& services,
                                      usize cacheBytes = CacheBytes) noexcept
        : services_(services), cacheBytes_(cacheBytes) {
    }

    Result<Description> Describe(const AssetId& texture) noexcept override;

    Result<SharedPtr<const TerrainPatchImage>>
    Find(const AssetId& texture, TerrainPatchImageChannel channel) noexcept override;

    // texture의 실패를 처음 물을 때만 참이다. 에셋이 바뀌거나, 까닭이 바뀌거나, 한 번 풀린 뒤에는
    // 다시 처음이다.
    bool ShouldReport(const AssetId& texture) noexcept override;

    uint64 Serial() const noexcept override {
        return serial_;
    }

    void BeginReview() noexcept override;
    void EndReview() noexcept override;

    // render target의 내용을 읽는 곳이다. 셸이 붙이고 떼며(null) targets보다 먼저 사라지지 않는다.
    void SetTargets(TerrainPatchTargets* targets) noexcept;

    // render target의 내용이 바뀌었다.
    void TargetsChanged() noexcept {
        ++serial_;
    }

    // 에셋 패키지가 바뀌었다. 푼 값은 내용이 그대로면 다시 쓴다.
    void PackagesChanged() noexcept;

    // 쥔 값과 기억한 실패를 모두 놓는다. 넘겨준 값은 받은 쪽이 놓을 때까지 산다.
    void Clear() noexcept;

    // 쥐고 있는 값의 수다.
    usize CachedCount() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        AssetId texture;
        TerrainPatchImageChannel channel = TerrainPatchImageChannel::Red;
        // 푼 때의 Describe 해시다.
        ContentHash state;
        SharedPtr<const TerrainPatchImage> image;
        uint64 lastUse = 0;
    };

    // 풀지 못한 channel이다.
    struct Failure {
        AssetId texture;
        TerrainPatchImageChannel channel = TerrainPatchImageChannel::Red;
        // 풀려고 한 때의 Describe 해시다.
        ContentHash state;
        ErrorCode error = ErrorCode::None;
        bool isReported = false;
    };

    // 실패를 기억하지 않는 Describe다.
    Result<Description> DescribeTexture(const AssetId& texture) noexcept;

    // 텍스처를 풀어 돌려준다. 쥐지는 않는다.
    Result<SharedPtr<const TerrainPatchImage>> Decode(const AssetId& texture,
                                                      TerrainPatchImageChannel channel) noexcept;

    // 기억한 실패와 알린 것을 모두 버린다.
    void ForgetFailures() noexcept;
    // 없으면 failures_의 수다.
    usize FindFailure(const AssetId& texture, TerrainPatchImageChannel channel) const noexcept;
    void NoteFailure(const AssetId& texture, TerrainPatchImageChannel channel,
                     const ContentHash& state, ErrorCode error) noexcept;
    void NoteSuccess(const AssetId& texture, TerrainPatchImageChannel channel) noexcept;

    // 넘친 만큼 오래 쓰지 않은 것부터 놓는다. 방금 쓴 것은 남긴다.
    void Trim() noexcept;

    editor::EditorWorldServices& services_;
    usize cacheBytes_ = CacheBytes;
    TerrainPatchTargets* targets_ = nullptr;
    Array<Entry> entries_{TerrainAllocator()};
    Array<Failure> failures_{TerrainAllocator()};
    // 묻지 못해 알린 텍스처다. 풀지 못한 것은 failures_에 적는다.
    Array<AssetId> reported_{TerrainAllocator()};
    uint64 uses_ = 0;
    uint64 serial_ = 1;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
