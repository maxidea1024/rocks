#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 열린 채 재임포트(AssetService::ReimportOpen)가 이미 있던 객체를 쓰기 직전에 알리는 곳이다
// (Docs/Design/MeshEditor 10.10절 3). 부르는 쪽은 여기서 옛 값을 기록해, 재임포트가 실패하거나
// 사용자가 실행 취소할 때 되돌린다. 이번 재임포트가 만든 객체는 알리지 않는다.
//
// 사용 예:
//   class Recorder final : public AssetReimportObserver {
//   public:
//       Result<void> OnBeforeWrite(AssetId, ObjectHandle object) noexcept override {
//           return history.RecordObject(object);
//       }
//   };
class AssetReimportObserver {
public:
    // package의 대표 에셋 object를 처음 쓰기 직전이다. 객체마다 한 번 부른다. 실패를 돌려주면 그
    // 객체를 쓰지 않고 재임포트 전체가 그 오류로 실패한다. 이 안에서 집합의 패키지를 열거나 닫지
    // 않는다.
    virtual Result<void> OnBeforeWrite(AssetId package, ObjectHandle object) noexcept = 0;

protected:
    ~AssetReimportObserver() = default;
};

} // namespace rocks
