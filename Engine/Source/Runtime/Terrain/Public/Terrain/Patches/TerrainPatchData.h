#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

struct TerrainPatchImage;

// 텍스처 패치가 에셋 없이 스스로 갖는 높이나 weight다(Docs/Design/Terrain 15.9절 — UE
// ULandscapeTextureBackedRenderTargetBase의 내부 텍스처). 만든 뒤에는 바뀌지 않으므로 어느
// 스레드에서나 읽는다. id는 내용에서 나온다: 같은 내용은 같은 id다.
//
// 사용 예(2 × 2 언덕을 패치에 넣기):
//   Array<uint16> heights(TerrainAllocator());
//   ...   // 위 줄부터 4개, 32768이 지형의 z 0
//   auto data = TerrainPatchData::MakeHeights(IntVec2(2, 2), Move(heights));
//   auto id = patch.AddData(data.Value());
//   (void)patch.SetHeightData(id.Value());
class ROCKS_TERRAIN_API TerrainPatchData {
    // MakeHeights와 MakeWeights만 만든다.
    struct Token {};

public:
    // 한 변의 가장 큰 texel 수다.
    static constexpr int32 MaxSize = 4096;

    TerrainPatchData(Token, IntVec2 size, Array<uint16>&& heights, Array<uint8>&& weights,
                     Array<uint8>&& alpha) noexcept;
    TerrainPatchData(const TerrainPatchData&) = delete;
    TerrainPatchData& operator=(const TerrainPatchData&) = delete;

    // heights는 heightmap 값이고 위 줄부터 size.x × size.y개다. alpha는 비었거나 같은 수다. 오류:
    // 크기가 1–MaxSize 밖이거나 개수가 맞지 않으면 InvalidArgument, 할당 실패.
    static Result<SharedPtr<const TerrainPatchData>>
    MakeHeights(IntVec2 size, Array<uint16>&& heights,
                Array<uint8>&& alpha = Array<uint8>(TerrainAllocator())) noexcept;

    // weights는 255가 1이다. 나머지는 MakeHeights와 같다.
    static Result<SharedPtr<const TerrainPatchData>>
    MakeWeights(IntVec2 size, Array<uint8>&& weights,
                Array<uint8>&& alpha = Array<uint8>(TerrainAllocator())) noexcept;

    const Guid& Id() const noexcept {
        return id_;
    }

    // 내용의 해시다. 병합한 상태에 쓴다.
    const ContentHash& State() const noexcept {
        return state_;
    }

    IntVec2 Size() const noexcept {
        return size_;
    }

    bool HoldsHeights() const noexcept {
        return !heights_.IsEmpty();
    }

    bool HoldsAlpha() const noexcept {
        return !alpha_.IsEmpty();
    }

    // 높이 묶음이 아니면 비었다.
    Span<const uint16> Heights() const noexcept {
        return heights_.View();
    }

    // weight 묶음이 아니면 비었다.
    Span<const uint8> Weights() const noexcept {
        return weights_.View();
    }

    Span<const uint8> Alpha() const noexcept {
        return alpha_.View();
    }

    // 병합이 읽는 값으로 푼다: 높이는 0–65535, weight는 0–1이다. 오류: 할당 실패.
    Result<SharedPtr<const TerrainPatchImage>> MakeImage() const noexcept;

    // alpha를 0–1로 푼다. 오류: alpha가 없으면 NotFound, 할당 실패.
    Result<SharedPtr<const TerrainPatchImage>> MakeAlphaImage() const noexcept;

private:
    static Result<SharedPtr<const TerrainPatchData>> Make(IntVec2 size, Array<uint16>&& heights,
                                                          Array<uint8>&& weights,
                                                          Array<uint8>&& alpha) noexcept;

    IntVec2 size_;
    Array<uint16> heights_;
    Array<uint8> weights_;
    Array<uint8> alpha_;
    ContentHash state_;
    Guid id_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
