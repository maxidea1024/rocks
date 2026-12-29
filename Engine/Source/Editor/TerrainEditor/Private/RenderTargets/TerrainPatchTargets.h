#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/TerrainAllocator.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

namespace rocks {

class TerrainTargetStore;

// 텍스처 패치가 읽는 render target의 내용이다(Docs/Design/Terrain 17.10절). 패치가 물어 온 render
// target을 잡고, 누가 그릴 때마다 mip 0을 읽어 와 다음 내용이 올 때까지 쥔다. 읽기는 render
// target마다 한 번에 하나다.
//
// 사용 예(TerrainTargetShell):
//   TerrainPatchTargets targets(store);
//   images.SetTargets(&targets);            // 이제 패치가 render target을 읽는다
//   // 프레임마다:
//   if (targets.Update()) { images.TargetsChanged(); }   // 다음 Tick이 다시 견준다
//   // 셸이 떨어지기 전에:
//   targets.Clear();
//   images.SetTargets(nullptr);
//
// 오류: 읽는 중이면 NotReady, 아무도 그리지 않았으면 NotFound, 셸이 붙지 않았으면(명령줄)
// Unsupported, 나머지는 텍스처 캐시의 오류다.
//
// 스레드: 게임 스레드 전용이다. 수명: store가 더 오래 산다.
class TerrainPatchTargets {
public:
    using Description = TerrainPatchImageSource::Description;

    explicit TerrainPatchTargets(TerrainTargetStore& store) noexcept : store_(store) {
    }

    // Clear를 부른다.
    ~TerrainPatchTargets();

    TerrainPatchTargets(const TerrainPatchTargets&) = delete;
    TerrainPatchTargets& operator=(const TerrainPatchTargets&) = delete;

    // 쥔 내용의 크기와 해시다. 처음 묻는 render target은 다음 Update가 잡고 읽는다.
    Result<Description> Describe(const AssetId& target) noexcept;

    // 쥔 내용에서 푼 channel 하나다. 오류: 위의 것과, channel을 읽을 수 없는 형식 Unsupported.
    Result<SharedPtr<const TerrainPatchImage>> Decode(const AssetId& target,
                                                      TerrainPatchImageChannel channel) noexcept;

    // target의 내용을 기다리는 중인지다.
    bool IsPending(const AssetId& target) const noexcept;

    // 두 호출 사이에 Describe로 묻지 않은 것은 더 읽지 않는다. 그린 것이 있으면 Clear까지 잡고
    // 있는다: 놓으면 내용이 사라져, undo로 되돌린 패치가 빈 render target을 본다. 모든 패치를 묻지
    // 못했으면 EndReview를 부르지 않는다.
    void BeginReview() noexcept;
    void EndReview() noexcept;

    // 새로 그린 것을 읽기 시작하고 온 결과를 받는다. Describe의 답이 하나라도 달라졌으면 참이다.
    bool Update() noexcept;

    // 잡지 못한 것(없는 에셋)과 읽지 못한 것을 다음 Update가 다시 하게 한다. 에셋이 바뀌었을 때
    // 부른다.
    void RetryFailed() noexcept;

    // 결과를 기다리는지다(셸이 프레임을 이어 간다).
    bool IsBusy() const noexcept;

    // 모두 놓는다. 다시 물으면 처음부터 읽는다.
    void Clear() noexcept;

    // 아는 render target의 수다. 묻는 패치가 없어 잡고만 있는 것도 센다.
    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        AssetId target;
        bool isAsked = true;
        bool isAcquired = false;
        // 묻는 패치가 없어 잡고만 있다. 읽지 않는다.
        bool isKept = false;
        // version과 revision이 있다: 마지막으로 읽기를 시작한 때의 텍스처와 내용의 번호다.
        bool hasRead = false;
        // 마지막 읽기가 실패했다.
        bool hasReadFailed = false;
        uint64 version = 0;
        uint64 revision = 0;
        // 기다리는 읽기다. 0이면 없다.
        uint64 read = 0;
        // None이면 image와 description이 있다.
        ErrorCode error = ErrorCode::NotReady;
        RenderTargetRead image;
        Description description;
    };

    Entry* Find(const AssetId& target) noexcept;
    // target을 찾거나 더하고 물은 것으로 적는다.
    Result<Entry*> Ask(const AssetId& target) noexcept;
    // 답이 달라졌으면 참이다.
    bool Advance(Entry& entry) noexcept;
    bool Take(Entry& entry) noexcept;
    // 쥔 내용을 버리고 error를 답으로 한다. 답이 달라졌으면 참이다.
    static bool Fail(Entry& entry, ErrorCode error) noexcept;
    void CancelRead(Entry& entry) noexcept;
    void Release(Entry& entry) noexcept;
    // 놓으면 사라질 내용이 있는지다.
    bool HasContents(const Entry& entry) const noexcept;

    TerrainTargetStore& store_;
    Array<Entry> entries_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
