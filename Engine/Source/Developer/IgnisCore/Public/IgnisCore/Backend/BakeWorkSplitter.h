#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

namespace rocks::ignis {

// 긴 계산을 여러 스레드에 나누는 계약이다(Docs/Design/Ignis 14.11.7절). IgnisCore는 scheduler를
// 모르므로 부르는 쪽(BakeRunner)이 구현한다.
//
// 예:
//   const ErrorCode error = splitter.ForEach(height, [&](usize row) noexcept {
//       return ComputeRow(row);
//   });
class BakeWorkSplitter {
public:
    // body는 ForEach가 준 함수 객체다.
    using Piece = ErrorCode (*)(const void* body, usize index) noexcept;

    virtual ~BakeWorkSplitter() = default;

    // piece(body, 0..count)를 모두 부르고 끝날 때까지 기다린다. 순서와 스레드는 정하지 않는다.
    // 하나라도 실패하면 남은 조각을 그만두고 그 오류를, 취소를 요청받았으면 Cancelled를 돌려준다.
    virtual ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept = 0;

    // 진행률에 끝낸 일의 양을 더한다. 조각 안에서 불러도 된다.
    virtual void AddProgress(uint64 work) noexcept = 0;

    // body(번호)를 나눠 부른다. body는 ErrorCode를 돌려주는 const 함수 객체이고, 번호가 다르면
    // 함께 불린다. 결정적 부동소수점 상태에서 부른다.
    template <class Body>
    ErrorCode ForEach(usize count, const Body& body) noexcept {
        return RunPieces(
            count,
            [](const void* context, usize index) noexcept {
                ErrorCode error = ErrorCode::None;
                RunDeterministicBody(
                    [&]() noexcept { error = (*static_cast<const Body*>(context))(index); });
                return error;
            },
            &body);
    }
};

} // namespace rocks::ignis
