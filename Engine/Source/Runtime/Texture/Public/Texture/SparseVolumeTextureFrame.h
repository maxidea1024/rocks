#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Texture/SparseVolumeTextureData.h>

// sparse volume texture 한 프레임의 쿠킹 저장 값이다(Docs/Design/Renderer 48.11절 4). 객체 필드에는
// 크기·변환과 bulk ref 둘만 두고, 로드 때 상주하는 데이터(page topology·tile 위치·root tile)는
// 패키지 안 bulk 하나로 둔다. 객체가 들어가는 패키지 섹션은 64 MiB까지라서 긴 시퀀스를 필드로 담을
// 수 없다.
//
// resident bulk의 배치다(모두 little-endian, n = page 수, t = tile 수):
//
//   | 판 | mip 수 | n | t | 첫 streaming tile | root byte 수 |                  u32 여섯
//   | mip마다 page 시작·page 수 |                                             u32 × 2 × mip 수
//   | page 좌표 × n | tile 번호 × n | 부모 번호 × n | tile 데이터 시작 × (t + 1) |      u32
//   | 속성 A voxel 수 × t |                                                             u16
//   | root tile byte |
namespace rocks {

// resident 배치의 판이다(배치가 바뀌면 올린다 — 쿠킹의 너겟 키에 들어간다).
inline constexpr uint32 SparseVolumeTextureResidentVersion = 1;

ROCKS_STRUCT()
struct SparseVolumeTextureFrame {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() SparseVolumeTextureHeader header;
    // 프레임 voxel 공간 → 볼륨 로컬 공간이다(UE 프레임 FTransform).
    ROCKS_PROPERTY() Transform3d transform;
    // 로드 때 상주하는 데이터다(위 배치). 렌더링하지 않는 전용 서버의 쿠킹에서는 비어 있다.
    ROCKS_PROPERTY() BulkDataRef resident;
    // root가 아닌 tile의 byte다(스트리밍 bulk). 그런 tile이 없으면 비어 있다.
    ROCKS_PROPERTY() BulkDataRef streamableMips;
};

// 프레임의 header 밖 데이터를 resident 배치로 out에 쓴다(앞 내용은 지운다). 오류: 프레임이
// ValidateSparseVolumeTextureFrame을 지나지 못하면 그 오류, 할당 실패.
ROCKS_TEXTURE_API Result<void>
EncodeSparseVolumeTextureFrame(const SparseVolumeTextureFrameData& frame,
                               Array<uint8>& out) noexcept;

// resident byte를 header와 streamable byte 수(streamableMips.rawBytes)로 out에 푼다. 끝에서
// ValidateSparseVolumeTextureFrame을 지나므로 성공한 결과는 바로 써도 된다. 오류: 판이 다르거나
// 크기·내용이 맞지 않음 CorruptData, header 오류 InvalidArgument, 할당 실패. 실패하면 out의 내용을
// 쓰지 않는다.
//
// 사용 예(패키지에서 읽기):
//   const SparseVolumeTextureFrame& frame = asset.frames[index];
//   auto bytes = package.BulkBytes(frame.resident);
//   if (!bytes) { ... }
//   SparseVolumeTextureFrameData data(allocator);
//   if (auto decoded = DecodeSparseVolumeTextureFrame(frame.header, bytes.Value(),
//                                                     frame.streamableMips.rawBytes, data);
//       !decoded) { ... }
ROCKS_TEXTURE_API Result<void>
DecodeSparseVolumeTextureFrame(const SparseVolumeTextureHeader& header, Span<const uint8> resident,
                               uint64 streamableBytes, SparseVolumeTextureFrameData& out) noexcept;

} // namespace rocks
