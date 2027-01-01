#pragma once

#include "LevelLoaderRead.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightingPartPayload.h>

namespace rocks::level_detail {

// 레벨 요청 하나가 읽는 구운 조명 몫이다(Docs/Design/Ignis 14.17.6절 — LevelLoader::Request의 칸).
// 스트리밍 레벨의 쿠킹 패키지에서 주 본문이나 셀 하나의 몫 byte를 읽어 풀고, 몫이 쓰는 텍스처를
// 상주시킨다.
//
// 조명 때문에 레벨 편입을 막지 않는다. 텍스처 하나나 byte를 쓰지 못하면 Warning을 한 번 남기고 몫
// 전체를 버린다. 셀에 볼륨의 벽돌이 있으면 텍스처가 실패해도 볼륨은 남긴다(벽돌은 텍스처를 쓰지
// 않는다). 주 몫은 광원을 굽지 않은 것으로 그리므로 볼륨을 남기면 빛이 겹친다. 벽돌의 byte는 읽지
// 않는다.
//
// 순서: Open → RequestTexture(모든 텍스처) → StartRead → 읽기 끝 → BeginDecode → Decode(worker) →
// 기다리는 텍스처 없음 → Take. Decode 밖은 게임 스레드다. Decode가 도는 동안 게임 스레드가 불러도
// 되는 것은 FinishTexture·Release·SetPriority와 상태 보기다.
class LevelLoaderLighting {
public:
    explicit LevelLoaderLighting(Allocator& allocator) noexcept;
    LevelLoaderLighting(const LevelLoaderLighting&) = delete;
    LevelLoaderLighting& operator=(const LevelLoaderLighting&) = delete;

    // level의 주 몫이나 cell(NoStreamingCell이 아니면) 몫의 정보를 옮긴다. 몫이 없으면 빈
    // 상태로 성공한다. record는 그 셀의 기록이고 주 몫이면 null이다. 부르는 동안만
    // 본다. 오류: 할당 실패.
    Result<void> Open(AssetId asset, const LevelAsset& level, int32 cell,
                      const StreamingCellRecord* record) noexcept;

    // 아직 읽을 몫이 있는지다(없거나 버렸으면 거짓).
    bool IsActive() const noexcept {
        return active_;
    }

    usize TextureCount() const noexcept {
        return textures_.Size();
    }

    // 텍스처 하나를 요청한다. ready가 비면 callback 없이 요청만 한다(BlockTextures가 기다린다).
    void RequestTexture(AssetManager& manager, usize index, LoadPriority priority,
                        AssetReadyCallback&& ready) noexcept;
    // 텍스처 하나의 결과를 받는다. 기다리던 것이 아니면 받은 lease를 놓기만 한다.
    void FinishTexture(usize index, Result<AssetLease> lease) noexcept;
    // 기다리는 텍스처를 호출 스레드에서 읽는다.
    void BlockTextures(AssetManager& manager, LoadPriority priority, const char* site) noexcept;

    bool IsWaitingTextures() const noexcept {
        return waiting_ != 0;
    }

    // 몫의 byte 읽기를 건다. 패키지 안 bulk면 바로 끝난다. package는 lease가 쥔 레벨 패키지다.
    void StartRead(AssetManager& manager, const AssetLease& lease, ObjectHandle package,
                   LoadPriority priority) noexcept;

    bool IsReading() const noexcept {
        return read_.IsValid() && !mark_.IsDone();
    }

    void WaitRead() noexcept;
    // 걸린 읽기를 취소한다. 완료는 그 뒤에 온다(IsReading).
    void CancelRead() noexcept;
    // 걸린 읽기와 기다리는 텍스처의 우선순위를 바꾼다. 오류: AssetManager::SetPriority의 오류.
    Result<void> SetPriority(AssetManager& manager, LoadPriority priority) noexcept;

    // 읽기가 끝난 뒤 풀 준비를 한다(결과를 담을 것을 만든다).
    void BeginDecode() noexcept;
    // 몫을 푼다. 아무 스레드에서나 부른다. BeginDecode가 준비하지 않았으면 아무 일도 없다.
    void Decode() noexcept;

    // 푼 몫과 텍스처 lease를 꺼낸다. lease는 leases 뒤에 붙는다. 읽을 몫이 없거나 버렸으면 null이고
    // leases는 그대로다. package는 몫이 가질 레벨 패키지 lease의 원본이다.
    SharedPtr<const LevelLightingPayload> Take(AssetManager& manager, const AssetLease& package,
                                               Array<AssetLease>& leases) noexcept;

    // 몫을 버리고 Warning을 남긴다. step은 실패한 단계("loaded", "read", "decoded")다. 이미
    // 버렸으면 아무 일도 없다.
    void Drop(StringView step, ErrorCode error) noexcept;

    // 요청이 취소되거나 실패했다. 걸린 읽기를 취소하고 텍스처를 놓는다(로그 없음).
    void Release() noexcept;

private:
    // 모든 텍스처를 놓는다.
    void ReleaseTextures() noexcept;

    struct Texture {
        AssetId asset{};
        LoadTicket ticket;
        AssetLease lease;
        bool waiting = false;
    };

    Allocator& allocator_;
    // 진단에 쓰는 레벨과 셀이다.
    AssetId asset_{};
    int32 cell_ = -1;
    bool active_ = false;
    // 텍스처를 읽지 못해 볼륨만 남긴다(셀).
    bool volumeOnly_ = false;
    BulkDataRef part_{};
    WorldBodyCodec codec_ = WorldBodyCodec::None;
    uint64 rawBytes_ = 0;
    Array<BulkDataRef> bulk_;
    Array<Texture> textures_;
    usize waiting_ = 0;
    // 몫의 byte다: sidecar면 buffer_, 패키지 안이면 Package bulk span이다.
    StreamedBulk streamed_;
    BulkReadHandle read_;
    ReadMark mark_;
    Array<uint8> buffer_;
    Span<const uint8> stored_{};
    // Decode(worker)가 쓰는 칸이다.
    bool decoding_ = false;
    SharedPtr<LightingPartPayload> payload_;
    Array<uint8> decoded_;
    ErrorCode decodeError_ = ErrorCode::None;
};

} // namespace rocks::level_detail
