#pragma once

#include "PlumeFrontEntryRange.h"
#include "PlumeFrontEntryVariable.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 맵 히스토리 표다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.17-InitializeParticle.ko.md
// PU4f2d1b). 마지막 모으기 번역이 UE 히스토리 순회 차례로 걸어 채우고, 마지막 번역이 CopyFrom으로
// 받아 호출 입구 평가에 쓴다. 변수·구간·틀 경로·저장 값 byte를 따로 모아 둔다.
class FrontEntryTable {
public:
    explicit FrontEntryTable(Allocator& allocator) noexcept;

    // name의 변수 자리다. 없으면 -1이다.
    int32 Find(Name name) const noexcept;

    usize Size() const noexcept {
        return variables_.Size();
    }

    FrontEntryVariable& Variable(usize index) noexcept {
        return variables_[index];
    }

    const FrontEntryVariable& Variable(usize index) const noexcept {
        return variables_[index];
    }

    // 변수를 끝에 더한다. 메모리가 모자라면 false다.
    bool Add(const FrontEntryVariable& variable) noexcept;

    // 틀 경로를 담고 그 자리를 offset에 둔다(바로 앞 경로와 같으면 그 자리를 다시 쓴다). 메모리가
    // 모자라면 false다.
    bool AppendPath(Span<const Guid> path, uint32& offset) noexcept;

    Span<const Guid> Path(uint32 offset, uint32 count) const noexcept;

    // 저장 값 byte를 담고 그 자리를 offset에 둔다. 메모리가 모자라면 false다.
    bool AppendStored(Span<const uint8> bytes, uint32& offset) noexcept;

    // variable의 첫 접촉 핀 저장 값 byte다(hasStored가 거짓이면 빈 범위).
    Span<const uint8> Stored(const FrontEntryVariable& variable) const noexcept;

    // 구간을 끝에 더하고 그 자리를 index에 둔다. 메모리가 모자라면 false다.
    bool AddRange(const FrontEntryRange& range, usize& index) noexcept;

    FrontEntryRange& Range(usize index) noexcept {
        return ranges_[index];
    }

    const FrontEntryRange& Range(usize index) const noexcept {
        return ranges_[index];
    }

    // path가 같은 구간 자리다. 없으면 -1이다.
    int32 FindRange(Span<const Guid> path) const noexcept;

    // 걷기가 끝까지 갔는가다(WalkHistory가 성공하면 MarkComplete). 끝난 표에서 맵 입력이 연결된
    // 호출의 구간이 없으면 모으기와 마지막 번역이 어긋난 것이다(InternalError).
    bool Complete() const noexcept {
        return complete_;
    }

    void MarkComplete() noexcept {
        complete_ = true;
    }

    // other 전체로 바꾼다. 메모리가 모자라면 false다.
    bool CopyFrom(const FrontEntryTable& other) noexcept;

    // 두 틀 경로가 같은가(Guid 차례 비교).
    static bool PathsEqual(Span<const Guid> left, Span<const Guid> right) noexcept;

private:
    Array<FrontEntryVariable> variables_;
    Array<FrontEntryRange> ranges_;
    Array<Guid> paths_;
    Array<uint8> bytes_;
    // 마지막으로 담은 경로 자리다(같은 틀 MapGet이 이어지면 다시 쓴다).
    uint32 lastPathOffset_ = 0;
    uint32 lastPathCount_ = 0;
    bool hasLastPath_ = false;
    bool complete_ = false;
};

} // namespace rocks::plume_compiler_detail
