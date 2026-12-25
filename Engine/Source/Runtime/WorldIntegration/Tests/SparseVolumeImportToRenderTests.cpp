#include "../../../Developer/TextureTools/Tests/SparseVolumeCookTestSupport.h"
#include "SparseVolumeRuntimeTestSupport.h"

// VDB 가져오기 → 쿠킹 → 런타임 로드 → 렌더 캐시를 잇는 끝단 시험이다(Docs/Design/Renderer 48.11절 9
// SVT5d). 단계마다의 규칙은 각 모듈의 시험이 보고, 여기서는 마지막 desc와 스트리밍 읽기가 원본을
// 빌더로 직접 만든 것과 같은지만 본다.
using namespace rocks;
namespace sparse_volume_import_to_render_tests_file {

using namespace rocks::sparse_volume_cook_test;
using rocks::svt_runtime_test::SvtRuntime;

namespace {

constexpr uint64 SmokeAsset = 41;

void RecordRead(render::RenderSparseVolumeTextureStreamRead& read, ErrorCode error) noexcept {
    *static_cast<ErrorCode*>(read.owner) = error;
}

template <typename Value>
Span<const uint8> AsBytes(Span<const Value> values) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                             values.Size() * sizeof(Value));
}

} // namespace

TEST(WorldIntegration_SparseVolumeImportToRender) {
    CookScene editor("svt-render");
    AssetImportIds ids;
    ids.main = asset_test::FixedId(SmokeAsset);
    const StringView settings[] = {"prefetchFrameCount=1"};
    REQUIRE(editor.ready && PutSmoke(editor, "s") &&
            editor.Import("/Game/S", "s_2.vdb", {}, settings, ids));
    SparseVolumeTextureCookProcessor processor;
    CookOutput cooked(editor.allocator);
    REQUIRE(editor.Cook(processor, cooked) && !cooked.sidecar.Bytes().IsEmpty());
    const SparseVolumeTexture* texture = editor.Open();
    REQUIRE(texture != nullptr);

    SvtRuntime runtime;
    REQUIRE(runtime.ready &&
            runtime.AddCooked(SmokeAsset, cooked.sink.Take(), cooked.sidecar.Take()) &&
            runtime.Start());
    REQUIRE(runtime.cache->Acquire(ids.main) && runtime.Settle());
    CHECK(runtime.cache->Update() == 1);
    const SparseVolumeTextureRenderInfo info = runtime.InfoOf(SmokeAsset);
    REQUIRE(info.state == SparseVolumeTextureRenderState::Ready && info.desc != nullptr);
    const render::RenderSparseVolumeTextureDesc& desc = *info.desc;
    CHECK(desc.volumeResolution == texture->volumeResolution && desc.prefetchFrameCount == 1 &&
          desc.formatA == FormatOf(texture->formatA) &&
          desc.formatB == FormatOf(texture->formatB) && desc.fallbackB.x == 0.25f);
    REQUIRE(desc.frames.Size() == 3 && info.placements.Size() == 3 && desc.streamSource != nullptr);
    // 빈 프레임은 볼륨보다 mip이 적다.
    CHECK(info.mipCount == texture->mipCount && info.mipCount == 3 &&
          desc.frames[2].mips.Size() == 1);
    bool anyRead = false;
    for (usize index = 0; index < 3; ++index) {
        SparseVolumeTextureFrameData expected(editor.allocator);
        Array<uint8> streamable(editor.allocator);
        REQUIRE(editor.BuildDirect(*texture, index, expected, streamable));
        const render::RenderSparseVolumeTextureFrameDesc& frame = desc.frames[index];
        CHECK(frame.pageTableResolution == expected.header.pageTableResolution &&
              frame.pageTableAabbMin == expected.header.pageTableAabbMin &&
              frame.firstStreamingTile == expected.streaming.firstStreamingTile &&
              frame.streamableBytes == expected.streamableBytes);
        REQUIRE(frame.mips.Size() == expected.topology.mips.Size());
        for (usize mip = 0; mip < frame.mips.Size(); ++mip) {
            CHECK(frame.mips[mip].pageOffset == expected.topology.mips[mip].pageOffset &&
                  frame.mips[mip].pageCount == expected.topology.mips[mip].pageCount);
        }

        CHECK(SameBytes(AsBytes(frame.pageCoords),
                        AsBytes(Span<const uint32>(expected.topology.pageCoords.View()))));
        CHECK(SameBytes(AsBytes(frame.tileIndices),
                        AsBytes(Span<const uint32>(expected.topology.tileIndices.View()))));
        CHECK(SameBytes(AsBytes(frame.parentIndices),
                        AsBytes(Span<const uint32>(expected.topology.parentIndices.View()))));
        CHECK(SameBytes(AsBytes(frame.tileDataOffsets),
                        AsBytes(Span<const uint32>(expected.streaming.tileDataOffsets.View()))));
        CHECK(SameBytes(AsBytes(frame.voxelCountsA),
                        AsBytes(Span<const uint16>(expected.streaming.voxelCountsA.View()))));
        CHECK(SameBytes(frame.rootData, expected.rootData.View()));
        CHECK(info.placements[index].transform.scale.x == 2.0f &&
              info.placements[index].volumeResolution == expected.header.virtualResolution);
        if (streamable.IsEmpty()) {
            continue;
        }

        Array<uint8> buffer(editor.allocator);
        REQUIRE(buffer.TryResize(streamable.Size()));
        ErrorCode error = ErrorCode::Cancelled;
        render::RenderSparseVolumeTextureStreamRead read;
        read.frame = static_cast<uint32>(index);
        read.destination = buffer.View();
        read.complete = &RecordRead;
        read.owner = &error;
        REQUIRE(desc.streamSource->Read(read, false));
        runtime.Drain();
        CHECK(error == ErrorCode::None && SameBytes(buffer.View(), streamable.View()));
        anyRead = true;
    }

    CHECK(anyRead);
    REQUIRE(runtime.cache->Release(ids.main));
}

} // namespace sparse_volume_import_to_render_tests_file
