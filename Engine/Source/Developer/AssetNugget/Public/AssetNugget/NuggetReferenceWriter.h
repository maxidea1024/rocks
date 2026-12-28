#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NuggetKeyWriter;

// 객체 참조 필드의 값을 키에 쓰는 쪽이다(Docs/Design/AssetSystem 9.1절 결정 2). 실행 중 handle은
// 실행마다 달라 키가 될 수 없으므로, 대상의 이름(패키지 id와 객체 경로 등)을 아는 호출자가 쓴다.
//
// 사용 예:
//   class PackageReferenceWriter final : public NuggetReferenceWriter {
//   public:
//       Result<void> Write(NuggetKeyWriter& writer, ObjectHandle object) noexcept override;
//   };
class NuggetReferenceWriter {
public:
    // object(null이 아닌 Hard 또는 Weak 참조)를 가리키는 값을 writer에 쓴다. 같은 대상은 어느
    // 실행에서나 같은 값이어야 한다. 실패하면 키 기록이 그 오류로 멈춘다.
    virtual Result<void> Write(NuggetKeyWriter& writer, ObjectHandle object) noexcept = 0;

protected:
    ~NuggetReferenceWriter() = default;
};

} // namespace rocks
