#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

// 장면 하나의 라이트맵 texel 상태다(Docs/Design/Ignis 14.19.6절). 셰이더가 읽을 버퍼의 내용을
// 그대로 갖는다. 목록은 통째로 바뀐다.
//
// 배치(낱말): 0 = 테이블의 칸 수 n, 1..2n = atlas 번호마다 {상태의 첫 낱말(0이면 모름),
// 너비 | 높이 << 16}, 그다음이 상태(texel마다 4 bit, 행 우선)다.
//
// 스레드: 렌더 lane 전용이다.
//
// 사용 예(RenderScene·Renderer가 부른다):
//   table.SetMaxElements(caps.limits.texelBufferElements);
//   if (auto reserved = table.Reserve(changes); !reserved) { return reserved; }
//   table.Apply(changes);                       // 실패하지 않는다
//   upload(table.Words());                      // Revision()이 바뀌었을 때만
class ROCKS_RENDERER_API RenderLightmapTexelTable {
public:
    static constexpr uint64 MaxBytes = RenderLightmapTexelMaxBufferBytes;
    static constexpr uint32 MaxElements = static_cast<uint32>(MaxBytes / sizeof(uint32));

    explicit RenderLightmapTexelTable(Allocator& allocator) noexcept;

    RenderLightmapTexelTable(const RenderLightmapTexelTable&) = delete;
    RenderLightmapTexelTable& operator=(const RenderLightmapTexelTable&) = delete;

    // 장치의 typed 버퍼 원소 한도(DeviceLimits::texelBufferElements)다. MaxElements보다 크면
    // MaxElements이고, 다음 Reserve부터 쓴다. 0이면 무시한다.
    void SetMaxElements(uint32 elements) noexcept {
        if (elements != 0) {
            maxElements_ = elements < MaxElements ? elements : MaxElements;
        }
    }

    // Apply가 쓸 자리를 잡는다. 오류: 할당 실패(목록은 그대로).
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 바뀐 목록을 받는다. 틀린 목록은 위반으로 세고 앞의 목록을 그대로 둔다. 상한을 넘는
    // atlas부터는 싣지 않고 Warning을 한 번 낸다(화면에서 "모름"이다).
    void Apply(const SceneChangeList& changes) noexcept;

    // 버퍼의 내용이다. 목록이 비면 비어 있다.
    Span<const uint32> Words() const noexcept {
        return words_.View();
    }

    // 목록이 바뀔 때마다 커진다. 0은 받은 적이 없음이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

private:
    Array<uint32> words_;
    uint32 maxElements_ = MaxElements;
    uint64 revision_ = 0;
    uint64 contractViolations_ = 0;
    bool isOverflowReported_ = false;
};

} // namespace rocks::render
