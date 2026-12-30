#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/StreamedBulk.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLighting/Volume/PackedVolumeLayers.h>
#include <StaticLighting/Volume/VolumeLightmapView.h>
#include <StaticLightingWorld/Found/VolumeLightmapFound.h>

namespace rocks {

// 등록부에서 찾은 볼륨 라이트맵 하나의 byte를 읽는다(Docs/Design/Ignis 14.6.8절). 패키지 안 bulk는
// 복제한 lease를 쥐고 그 자리를 가리킨다(Start가 바로 끝낸다). 쿠킹한 스트리밍 레벨의 sidecar
// bulk는 자기 메모리에 비동기로 읽는다. 스트리밍 셀의 벽돌은 층을 이은 bulk 하나라 한 번에
// 읽는다(14.17.7절).
//
// Start 뒤에는 등록부의 항목이 사라져도 된다. 값은 모두 복사했다.
//
// 스레드: 게임 스레드에서 쓴다. View가 준 byte는 이 객체가 사는 동안 아무 스레드에서 읽는다. 진행
// 중인 읽기는 객체의 소유권을 나눠 가지므로, 쓰는 쪽은 Cancel한 뒤 기다리지 않고 놓는다.
//
// 사용 예:
//   auto load = VolumeLightmapLoad::Start(allocator, *registry.Manager(), found);
//   ... 프레임마다
//   if (load.Value()->Poll() == VolumeLightmapLoad::State::Ready) {
//       const VolumeLightmapView view = load.Value()->View();
//   }
class ROCKS_STATICLIGHTINGWORLD_API VolumeLightmapLoad {
public:
    enum class State : uint8 {
        Loading,
        Ready,
        Failed
    };

    // found의 층을 모두 읽기 시작한다. 읽기 하나라도 시작하지 못하면 시작한 것을 취소하고 오류를
    // 돌려준다. 오류: 빈 found InvalidArgument, lease와 bulk의 오류(AssetManager::DuplicateLease,
    // Package::BulkBytes, OpenStreamedBulk), 할당 실패.
    static Result<SharedPtr<VolumeLightmapLoad>>
    Start(Allocator& allocator, AssetManager& manager, const VolumeLightmapFound& found,
          BulkReadPriority priority = BulkReadPriority::Normal) noexcept;

    explicit VolumeLightmapLoad(Allocator& allocator) noexcept;

    VolumeLightmapLoad(const VolumeLightmapLoad&) = delete;
    VolumeLightmapLoad& operator=(const VolumeLightmapLoad&) = delete;

    // 읽기의 진행이다. 끝난 읽기의 손잡이를 놓는다.
    State Poll() noexcept;

    // Failed의 이유다.
    ErrorCode Error() const noexcept;

    // 진행 중인 읽기를 취소한다. 그 뒤에는 Ready가 되지 않을 수 있다.
    void Cancel() noexcept;

    // 읽은 볼륨이다(Ready일 때만). 조각이면 색인이 비어 있다.
    VolumeLightmapView View() const noexcept;

    // 조각의 벽돌마다 바탕 색인의 칸이다(VolumeLightmapData::subLevelBrickPositions).
    Span<const IntVec3> SubLevelBrickPositions() const noexcept {
        return positions_.View();
    }

private:
    // 색인과 벽돌 층(PackedVolumeLayer의 차례)이다.
    static constexpr usize LayerCount = 1 + PackedVolumeLayerCount;

    // bulk 하나의 읽기다.
    struct Source {
        BulkDataRef data;
        Span<const uint8> bytes;
        // sidecar에서 읽을 때 buffer_ 안의 자리다.
        usize offset = 0;
        bool isStreamed = false;
        BulkReadHandle handle;
        // 읽기가 끝날 때까지 객체를 살려 둔다. callback이 놓는다.
        SharedPtr<VolumeLightmapLoad> owner;
    };

    Result<void> Open(AssetManager& manager, const VolumeLightmapFound& found) noexcept;
    // 패키지 안 bulk의 자리를 잡고, 나머지는 sidecar에서 읽을 것으로 표시한다.
    Result<void> Resolve(AssetManager& manager) noexcept;
    Result<void> Read(AssetManager& manager, const SharedPtr<VolumeLightmapLoad>& self,
                      BulkReadPriority priority) noexcept;
    static void OnRead(void* context, const BulkReadResult& result) noexcept;

    VolumeLightmapView header_;
    Array<IntVec3> positions_;
    AssetLease lease_;
    Array<uint8> buffer_;
    // 층마다 하나이거나, 층을 이은 bulk면 첫 칸만 쓴다. 빈 것은 읽지 않는다.
    Source sources_[LayerCount];
    VolumeLightmapLayerView layers_[LayerCount];
    // 끝나지 않은 읽기 수와 첫 오류다.
    platform::Atomic<uint32> remaining_;
    platform::Atomic<uint32> error_;
};

} // namespace rocks
