#pragma once

#include "../Validity/PassingFailure.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>

namespace rocks::bake_texture {

// 텍스처 하나를 쓸 수 없는 까닭이다. 할당 실패만 함수의 오류로 올라가고, 나머지(에셋 문제)는 여기에
// 남아 부르는 쪽이 진단으로 바꾼다(하늘·IES IGN030, 머티리얼 IGN034).
//
// 사용 예:
//   if (auto read = package.BulkBytes(ref); !read) {
//       return failure.Report(read.Error(), AssetDiagnosticCode::InvalidSource);
//   }
struct BakeTextureFailure {
    bool failed = false;
    // 원본도 쿠킹 데이터도 없다.
    bool missing = false;
    // 잠깐의 실패라 에셋이 그대로여도 다시 읽는다.
    bool isPassing = false;
    // 원인 진단이다(없으면 None).
    AssetDiagnosticCode cause = AssetDiagnosticCode::None;

    void Set(AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
        failed = true;
        cause = code;
    }

    // error가 할당 실패면 그대로 돌려주고, 아니면 까닭을 남기고 성공을 돌려준다.
    Result<void> Report(ErrorCode error,
                        AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        Set(code);
        isPassing = bake_validity::IsPassingFailure(error);
        return Result<void>::Success();
    }
};

} // namespace rocks::bake_texture
