#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Texture/SparseVolumeTexture.h>

// sparse volume texture 쿠킹 처리기다(Docs/Design/Renderer 48.11절 7). 가져온 원본
// (SparseVolumeTexture::sourceFrames)을 프레임마다 빌더로 만들어 상주 bulk(패키지 안)와 streamable
// bulk(sidecar)로 쓴다. 프레임 하나의 결과가 너겟 하나(bucket texture)다. 에디터 객체의 쿠킹 칸은
// 쓰는 동안만 채우고 되돌린다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   SparseVolumeTextureCookProcessor svtCook;
//   RegisterSparseVolumeTextureCookProcessor(&svtCook, table);
namespace rocks {

// 만든 프레임 byte를 메모리에 두는 합의 상한이다. 넘은 프레임은 크기와 해시만 남기고, 패키지를 쓸
// 때 너겟에서 다시 읽거나 다시 만든다. 결과 byte와 무관하다.
inline constexpr uint64 SparseVolumeCookResidentBytes = uint64{512} * 1024 * 1024;

// streamable bulk 시작의 정렬 하한이다(스트리밍 범위 읽기). 프로파일 정렬이 더 크면 그것을 쓴다.
inline constexpr uint32 SparseVolumeStreamingBulkAlignment = 4096;

// 처리기 정체성이다(쿠킹 패키지에 쓰는 칸·배치가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId SparseVolumeTextureCookProcessorId{
    Guid{0x524f434b53565443ull, 0x0000000000000001ull},
    Guid{0x524f434b53565456ull, 0x0000000000000001ull}};

// 너겟 키의 정체성이다(프레임을 만드는 규칙 — BuildSparseVolumeTextureFrame의 결과 — 이 바뀌면
// 버전 Guid를 바꾼다. 상주 배치는 SparseVolumeTextureResidentVersion이 따로 키에 들어간다).
inline constexpr NuggetProcessorId SparseVolumeTextureNuggetProcessorId{
    Guid{0x524f434b53565443ull, 0x0000000000000001ull},
    Guid{0x524f434b5356544eull, 0x0000000000000001ull}};

// 처리기다(TypeIdOf<SparseVolumeTexture>()에 등록 — 정적·애니메이션 둘에 쓰인다). 한 스레드에서
// 쓴다. 렌더링하지 않는 프로파일(graphicsBackends가 빈 전용 서버)은 원본을 읽지 않고 프레임의
// 크기·변환만 쓴다.
//
// Cook 오류(detail = 프레임 번호): 원본이 없거나 값이 틀리거나 손상 InvalidSource, 주소 방식 Border
// InvalidSetting(InvalidArgument), 만든 tile byte가 u32를 넘음 InvalidSource(CapacityExceeded),
// verify 불일치 NuggetMismatch(InvalidArgument), required 너겟 캐시 실패(진단 None — 원인 오류),
// 원본 읽기·쓰기 오류, 할당 실패.
class ROCKS_TEXTURETOOLS_API SparseVolumeTextureCookProcessor final : public CookProcessor {
public:
    // residentBytes는 SparseVolumeCookResidentBytes 자리다(시험은 작게 준다).
    explicit SparseVolumeTextureCookProcessor(
        uint64 residentBytes = SparseVolumeCookResidentBytes) noexcept
        : residentBytes_(residentBytes) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return SparseVolumeTextureCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 빌더를 부른 수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 Builds() const noexcept {
        return builds_;
    }

    // 마지막으로 만든 너겟 키다(시험 — 너겟 캐시가 없었으면 앞 값 그대로).
    const ContentHash& LastNuggetKey() const noexcept {
        return lastKey_;
    }

private:
    uint64 residentBytes_;
    mutable uint64 builds_ = 0;
    mutable ContentHash lastKey_{};
};

// 쿠킹 처리기 등록이다(AssetCookProcessorSetup — state = SparseVolumeTextureCookProcessor*, 명령
// 동안 산다). 오류: null state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_TEXTURETOOLS_API Result<void>
RegisterSparseVolumeTextureCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
