#pragma once

#include <AnimationGraph/AnimationProgramTables.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>

// 프로그램을 연결하는 파일들이 함께 쓰는 도우미다.
namespace rocks::animation_program_detail {

inline Result<void> LinkCorrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 범위가 표를 벗어나면 거짓이다.
template <typename T>
bool SliceTable(const Array<T>& table, AnimationProgramRange range, Span<const T>& out) noexcept {
    if (range.count > table.Size() || range.first > table.Size() - range.count) {
        return false;
    }

    out = Span<const T>(table.Data() + range.first, range.count);
    return true;
}

// 표를 프로그램의 메모리에 옮긴다.
template <typename T>
Result<Span<const T>> CopyToArena(FrameArena& arena, Span<const T> values) noexcept {
    auto copy = arena.TryNewArray<T>(values.Size());
    if (!copy) {
        return Result<Span<const T>>::Failure(copy.Error());
    }

    for (usize index = 0; index < values.Size(); ++index) {
        copy.Value()[index] = values[index];
    }

    return Result<Span<const T>>::Success(Span<const T>(copy.Value().Data(), copy.Value().Size()));
}

} // namespace rocks::animation_program_detail
