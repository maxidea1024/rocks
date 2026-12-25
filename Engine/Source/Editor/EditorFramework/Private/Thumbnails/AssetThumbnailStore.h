#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::editor {

// 썸네일 그림 긴 변의 픽셀 수다(Docs/Design/RocksStrata 52.4절 4 — UE DefaultThumbnailSize).
inline constexpr uint32 AssetThumbnailMaxSize = 256;

// 저장소 읽기의 상태다.
enum class AssetThumbnailRead : uint8 {
    // 아직 읽는 중이다.
    Pending,
    // 그림을 읽었다.
    Found,
    // 그림이 없거나 깨져 있다(깨진 파일은 저장소가 지운다).
    Missing
};

// 만든 썸네일을 열쇠로 두고 찾는 곳이다(Docs/Design/RocksStrata 52.4절 8). 셸은
// AssetThumbnailDiskStore(파일)를 쓰고, 서비스 시험은 메모리 구현으로 순서를 직접 진행한다. 읽기와
// 쓰기는 기다리지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)store.BeginRead(key);
//   ... 프레임마다 ...
//   store.Tick();
//   if (store.PollRead(key, image) == AssetThumbnailRead::Found) { /* image를 올린다 */ }
class AssetThumbnailStore {
public:
    virtual ~AssetThumbnailStore() noexcept = default;

    // key 그림 읽기를 시작한다. 시작했으면 끝날 때까지 PollRead로 거둔다. 오류: 같은 key를 읽는 중
    // AlreadyExists, 할당·작업 제출 실패.
    virtual Result<void> BeginRead(const ContentHash& key) noexcept = 0;
    // 읽기 결과를 거둔다. Pending이 아니면 그 읽기는 끝나고 Found면 out에 그림을 옮긴다. 시작하지
    // 않은 key는 Missing이다.
    virtual AssetThumbnailRead PollRead(const ContentHash& key,
                                        raster::RasterImage& out) noexcept = 0;
    // image(RGBA8, 변마다 AssetThumbnailMaxSize 이하)를 key로 쓴다. 쓰기 실패는 저장소가
    // Warning으로 남긴다(다음 실행에 다시 만든다). 오류: 형식·크기가 틀림 InvalidArgument,
    // 할당·작업 제출 실패.
    virtual Result<void> Write(const ContentHash& key, raster::RasterImage&& image) noexcept = 0;
    // 끝난 쓰기를 거둔다.
    virtual void Tick() noexcept = 0;
    // 화면이 기다리는 읽기가 있는가다(셸이 유휴 대기를 줄인다).
    virtual bool HasPendingWork() const noexcept = 0;
};

} // namespace rocks::editor
