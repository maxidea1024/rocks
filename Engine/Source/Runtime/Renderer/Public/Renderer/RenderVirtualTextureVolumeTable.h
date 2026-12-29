#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

// 런타임 가상 텍스처 하나가 쓰는 볼륨이다.
struct VirtualTextureVolumeChoice {
    RenderVirtualTextureId texture;
    // RenderVirtualTextureVolumeTable의 행이다.
    uint32 row = 0;
    // 같은 texture를 담겠다고 한, 쓸 수 있는 볼륨의 수(1 이상)다.
    uint32 candidates = 0;
    // 렌더러가 이 가상 텍스처를 만들지 못했다(SetUnavailable).
    bool isUnavailable = false;
};

// 장면의 가상 텍스처 볼륨 테이블이다(Docs/Design/VirtualTexture 5.3절). SceneChangeList의 제거 →
// 추가 → 값 교체를 slot handle 규칙으로 적용하고, 가상 텍스처마다 쓸 볼륨을 고른다. 계약을 어긴
// 명령(죽은 id, 오래된 generation, 잘못된 값, texture나 order를 바꾸는 갱신)은 Error 로그 뒤에
// 무시하고 센다.
//
// 스레드: 렌더러 lane 전용이다.
//
// 예:
//   RenderVirtualTextureVolumeTable table(allocator);
//   if (auto reserved = table.Reserve(changes); reserved) {
//       table.Apply(changes);
//       table.Choose(polyteUsable);
//       for (const VirtualTextureVolumeChoice& choice : table.Choices()) {
//           const RenderVirtualTextureVolumeDesc& volume = table.Desc(choice.row);
//       }
//   }
class ROCKS_RENDERER_API RenderVirtualTextureVolumeTable {
public:
    explicit RenderVirtualTextureVolumeTable(Allocator& allocator) noexcept;

    RenderVirtualTextureVolumeTable(const RenderVirtualTextureVolumeTable&) = delete;
    RenderVirtualTextureVolumeTable& operator=(const RenderVirtualTextureVolumeTable&) = delete;

    // 추가할 행까지 자리를 잡는다. Apply 앞에 부른다. 실패(OutOfMemory)하면 테이블은 그대로다.
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 제거 → 추가 → 값 교체 순으로 적용한다. Reserve가 성공한 뒤에만 부른다.
    void Apply(const SceneChangeList& changes) noexcept;

    // 가상 텍스처마다 쓸 볼륨을 고른다. 같은 texture면 order가 큰 볼륨이다. 크기가 0 이하인 축이
    // 있는 볼륨과, polyteUsable이 거짓일 때의 polyteOnly 볼륨은 빼고 고른다. 크기가 틀린 볼륨과
    // 후보가 둘 이상인 texture는 Warning을 한 번 남기고, 바로잡혔다가 다시 그렇게 되면 또 남긴다.
    // Apply 뒤에 프레임마다 부른다(바뀐 것이 없으면 바로 돌아온다).
    void Choose(bool polyteUsable) noexcept;

    // 마지막 Choose가 고른 것이다. texture마다 하나이고, 순서는 뜻이 없다.
    Span<const VirtualTextureVolumeChoice> Choices() const noexcept {
        return choices_.View();
    }

    // 고른 결과나 그 볼륨의 값이 바뀌었을 수 있을 때마다 오르는 번호다.
    uint64 ChoiceRevision() const noexcept {
        return choiceRevision_;
    }

    // texture가 쓰는 볼륨이다(마지막 Choose). 쓰는 볼륨이 없으면 nullptr다.
    const RenderVirtualTextureVolumeDesc* FindActive(RenderVirtualTextureId texture) const noexcept;

    // FindActive와 같지만, 만들지 못한 가상 텍스처면 nullptr다. 물체를 주 pass에서 뺄지 정할 때
    // 쓴다. 그림이 없는데 물체를 빼면 화면에서 사라진다.
    const RenderVirtualTextureVolumeDesc*
    FindDrawable(RenderVirtualTextureId texture) const noexcept;

    // 렌더러가 고른 볼륨의 가상 텍스처를 만들지 못했는지를 적는다. 다시 만들 때까지 남는다. 쓰는
    // 볼륨이 없는 texture면 아무것도 하지 않는다.
    void SetUnavailable(RenderVirtualTextureId texture, bool isUnavailable) noexcept;

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(rows_.Size());
    }

    bool IsRowAlive(uint32 row) const noexcept {
        return row < rows_.Size() && rows_[row].alive;
    }

    const RenderVirtualTextureVolumeDesc& Desc(uint32 row) const noexcept {
        return rows_[row].desc;
    }

    const RenderVirtualTextureVolumeDesc* Find(RenderVirtualTextureVolumeId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // desc가 계약에 맞으면 nullptr, 아니면 까닭(영어 상수)이다. 크기가 0 이하인 축은 계약 위반이
    // 아니다: 테이블에는 들어가고 Choose가 뺀다.
    static const char* ValidateDesc(const RenderVirtualTextureVolumeDesc& desc) noexcept;

private:
    struct Row {
        RenderVirtualTextureVolumeDesc desc;
        uint32 generation = 0;
        bool alive = false;
        // 크기가 틀렸다고 알렸다.
        bool scaleReported = false;
    };

    bool IsLive(RenderVirtualTextureVolumeId id) const noexcept;
    bool IsUsable(uint32 index) noexcept;
    void AddCandidate(uint32 index) noexcept;
    void ReportSharedTextures() const noexcept;
    void Violation(const char* command, RenderVirtualTextureVolumeId id,
                   const char* reason) noexcept;

    Array<Row> rows_;
    // 용량이 늘 rows_ 이상이라 Choose는 할당하지 않는다.
    Array<VirtualTextureVolumeChoice> choices_;
    Array<VirtualTextureVolumeChoice> previousChoices_;
    uint32 liveCount_ = 0;
    uint64 contractViolations_ = 0;
    uint64 choiceRevision_ = 0;
    bool changed_ = false;
    bool polyteUsable_ = false;
};

} // namespace rocks::render
