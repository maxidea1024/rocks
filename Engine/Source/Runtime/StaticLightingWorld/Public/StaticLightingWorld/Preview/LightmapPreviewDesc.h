#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLightingWorld/Preview/LightmapPreviewEntry.h>

namespace rocks {

// 굽는 중의 미리보기 하나의 모양이다(LevelLightingRegistry::BeginPreview). 굽는 동안 바뀌지 않는다.
struct LightmapPreviewDesc {
    // 계수의 수(색, 방향)와 계수 하나의 채널 수다(RGBA16F).
    static constexpr usize CoefficientCount = 2;
    static constexpr usize ChannelCount = 4;

    struct AtlasSize {
        uint32 width = 0;
        uint32 height = 0;
    };

    explicit LightmapPreviewDesc(Allocator& allocator) noexcept
        : levels(allocator), atlases(allocator), entries(allocator), staticLights(allocator) {
    }

    // 굽는 Level이다. 켜진 동안 이 Level의 게시된 라이트맵은 화면에 없다.
    Array<ObjectHandle> levels;
    Array<AtlasSize> atlases;
    // (key, lod) 오름차순이다.
    Array<LightmapPreviewEntry> entries;
    // 굽는 장면에 있고 굽는 Level의 것인 Static 광원의 키다(LightBakeKeyLess 오름차순). 미리보기가
    // 켜진 동안 이 광원의 빛은 라이트맵에만 있다. 굽지 않는 Level의 광원은 넣지 않는다. 그것은
    // 등록부의 답대로 그리고, 동적으로 그리면 그 빛이 닿는 항목을 쓰지 않는다. 굽기를 시작한 뒤에
    // 더한 광원도 들어 있지 않다.
    Array<LightBakeKey> staticLights;
    // 계수 둘을 되돌리는 값이다(LightmapInstanceEntry::scaleVectors의 HQ 둘과 같다). 미리보기는
    // 양자화하지 않아 모든 항목이 같은 값을 쓴다.
    Vec4 scaleVectors[CoefficientCount];
    Vec4 addVectors[CoefficientCount];
    // 진행 막대로 덧그릴 texel의 계수 둘이다(LightmapPreview::SetBar).
    Float16 barTexel[CoefficientCount][ChannelCount];
    // 하늘 가림을 함께 굽는 장면인지다.
    bool hasSkyOcclusion = false;
    // CPU 그림의 상한(byte)이다. 0이면 상한이 없다. 텍스처도 같은 크기다.
    uint64 maximumBytes = 0;
    // 굽기의 취소다. 취소되면 등록부가 다음 UpdateValidity에서 미리보기를 놓는다. 그래서 World를
    // 더 볼 수 없는 굽기도 화면을 되돌릴 수 있다. FinishPreview를 받은 뒤에는 보지 않는다.
    CancelToken cancel;
};

} // namespace rocks
