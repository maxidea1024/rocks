#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 장면 하나의 구획 테이블이다(Docs/Design/RayScene 4.2절 RayGeometries, 값의 뜻은
// Shared/RaySceneLayout.h). 인스턴스마다 이어진 자리를 준다.
//
// 사용 예:
//   auto held = records.Resize(row.records, sectionCount);     // 자리를 잡거나 바꾼다
//   if (held && held.Value()) { records.Set(row.records.first, value); }
//   (void)records.BuildRanges();                               // 갱신 끝에 한 번
//   table.Update(records.Values(), records.DirtyRanges());     // GPU 쪽
//   records.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RaySceneRecords {
public:
    explicit RaySceneRecords(Allocator& allocator) noexcept;

    // range를 count칸의 자리로 바꾸고 그만큼의 Set이 실패하지 않게 한다. 수가 같으면 자리는
    // 그대로다. 테이블이 가득 차면 거짓이고 range는 비었으며 한 번 알린다. 오류: 할당 실패(range는
    // 비었다).
    Result<bool> Resize(ElementRange& range, uint32 count) noexcept;

    // 자리를 놓고 range를 비운다.
    void Free(ElementRange& range) noexcept;

    // Resize 뒤의 Set 말고 count번의 Set이 더 실패하지 않게 한다. 오류: 할당 실패.
    Result<void> Reserve(uint32 count) noexcept {
        return dirty_.Reserve(count);
    }

    // Resize가 준 자리의 값을 바꾸고 올릴 것으로 표시한다.
    void Set(uint32 index, const shader::ShaderUint4& value) noexcept;

    // 바뀐 기록의 구간을 만든다. 오류: 할당 실패(표시는 남는다).
    Result<void> BuildRanges() noexcept {
        return dirty_.BuildRanges(static_cast<uint32>(values_.Size()));
    }

    Span<const shader::ShaderUint4> Values() const noexcept {
        return values_.View();
    }

    // 올려야 하는 기록의 구간이다. MarkUploaded까지 쌓인다.
    Span<const ElementRange> DirtyRanges() const noexcept {
        return dirty_.Ranges();
    }

    void MarkUploaded() noexcept {
        dirty_.Clear();
    }

private:
    Array<shader::ShaderUint4> values_;
    ElementRangeAllocator ranges_;
    DirtyElementList dirty_;
    bool fullReported_ = false;
};

} // namespace rocks::render
