#pragma once

#include <Core/Result.h>
#include <IgnisCore/Scene/BakeSurfaceImage.h>
#include <IgnisCore/Scene/BakeSurfaceSampling.h>

namespace rocks {

class ArchiveReader;
class ArchiveWriter;

// 표면 하나의 채널 다섯이다(Docs/Design/Ignis 14.9.5절). 있는 채널은 BakeChannelsOf가 정한다. 성분
// 수는 opacity만 1이고 나머지는 3이다(BakeSurfaceChannelInfo.h). normal은 접선 공간 값이고
// 정규화되어 있지 않을 수 있다(표본 뒤 쓰는 쪽이 정규화한다).
struct BakeSurfaceChannels {
    explicit BakeSurfaceChannels(Allocator& allocator) noexcept
        : albedo(allocator), opacity(allocator), transmission(allocator), emissive(allocator),
          normal(allocator) {
    }

    BakeSurfaceImage albedo;
    BakeSurfaceImage opacity;
    BakeSurfaceImage transmission;
    BakeSurfaceImage emissive;
    BakeSurfaceImage normal;
};

// 채널 다섯을 writer 뒤에 쓴다. chunk 6(BakeSceneFile.h)과 표면 캐시 값이 같은 표기다. 채널마다
// size u32, components u8, 값 개수 u64, float16 bit(u16 LE)다. 내용은 검사하지 않는다(장면은
// ValidateBakeScene이 본다). 오류: writer 오류(OutOfMemory·CapacityExceeded). 채널 하나가 100 MB에
// 이를 수 있으므로 writer의 ArchiveLimits::maxValueBytes를 넉넉히 준다.
ROCKS_IGNISCORE_API Result<void>
WriteBakeSurfaceChannels(ArchiveWriter& writer, const BakeSurfaceChannels& channels) noexcept;

// 채널 다섯을 읽어 out을 바꾼다. sampling은 값 길이 규칙을 정한다(BakeSurfaceImage). 뒤에 남는
// byte는 보지 않는다. 배열은 out의 채널마다의 allocator를 쓴다.
// 오류: 잘림·reader 한도, 성분 수가 0(없음)도 정해진 수도 아님, 길이가 맞지 않음, 격자 한 변이
// BakeInstanceGridMaxSize보다 큼, 유한하지 않은 값은 CorruptData다. 할당 실패는 OutOfMemory다.
// 실패하면 out의 내용은 정하지 않는다(쓰지 않는다).
//
// 예(캐시 값 읽기):
//   BakeSurfaceChannels channels(allocator);
//   if (auto read = ReadBakeSurfaceChannels(reader, BakeSurfaceSampling::Grid, channels);
//       !read || !reader.AtEnd()) { /* 손상 — 다시 평가 */ }
ROCKS_IGNISCORE_API Result<void> ReadBakeSurfaceChannels(ArchiveReader& reader,
                                                         BakeSurfaceSampling sampling,
                                                         BakeSurfaceChannels& out) noexcept;

} // namespace rocks
