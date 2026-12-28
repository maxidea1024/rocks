#pragma once

#include <Core/Result.h>

namespace rocks::editor {

// 문서를 고치는 명령이 들어가고 나올 때 부르는 문이다(Docs/Design/RocksStrata 54.3절). 도는 게임의
// World처럼 정해진 문맥(설정, 언어) 안에서만 고칠 수 있거나 지금 고칠 수 없는 때가 있는 문서에
// EditDocument::SetGate로 단다. 값 명령(EditCommands)은 다른 진입 검사를 모두 지난 뒤 Enter를
// 부르고, 명령이 끝날 때 Leave를 부른다. 한 명령 안에서 부른 명령이 다시 들어올 수 있으므로 짝을
// 센다. 문이 있는 문서는 구조 명령(WorldCommands)과 그래프 명령을 받지 않는다.
//
// 사용 예:
//   Result<void> Enter() noexcept override {
//       if (busy_) { return Result<void>::Failure(ErrorCode::Busy); }   // 명령은 Busy로 거부된다
//       ++depth_;
//       return Result<void>::Success();
//   }
//   void Leave() noexcept override { --depth_; }
//
// 문서보다 오래 산다. 소유 스레드 전용이다.
class EditDocumentGate {
public:
    // 오류면 명령이 그 오류로 거부되고 Leave는 부르지 않는다.
    virtual Result<void> Enter() noexcept = 0;
    virtual void Leave() noexcept = 0;

protected:
    ~EditDocumentGate() = default;
};

} // namespace rocks::editor
