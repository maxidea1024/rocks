#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

// 원천이 쿠킹 일을 넘기기 직전에 원천의 타입을 맞추는 interface다(Docs/Design/ScriptRuntime/
// 54-EI11.ko.md 54.6절 11b-D2).
namespace rocks {

class AssetIndex;

// 원천의 TypeRegistry에 든 타입을 바꿀 수 있는 쪽(원천 호스트의 Sparks 프로그램)이 구현한다.
// 원천은 일을 넘길 때마다 소유 스레드에서 한 번 부른다. 그때 준비 스레드는 쉬고 있고 원천 패키지
// 집합은 비어 있으므로 타입을 등록하거나 해제해도 된다. 그 밖의 때에는 바꾸지 않는다.
//
// 사용 예(원천 호스트):
//   class ScriptUpdater final : public EditorSourceTypeUpdater {
//       Result<bool> UpdateTypes(const AssetIndex& index, uint64 prepareThread) noexcept override;
//   };
//   EditorAssetSourceConfig config;
//   config.typeUpdater = &updater;       // 원천보다 오래 산다
class EditorSourceTypeUpdater {
public:
    // 타입을 지금 상태로 맞추고, 등록된 타입이 바뀌었으면 참을 돌려준다(원천이 클래스 기본값 표를
    // 다시 만든다). index는 이 일이 쿠킹할 때 읽을 색인이고 객체 주소는 원천이 사는 동안 같다.
    // prepareThread는 이 일을 할 스레드 번호다(platform::CurrentThreadId — Inline이면 지금
    // 스레드). 실패하면 그 준비 기록이 이 오류로 실패하고 다음 일에서 다시 부른다(타입은 바뀌었을
    // 수 있다).
    virtual Result<bool> UpdateTypes(const AssetIndex& index, uint64 prepareThread) noexcept = 0;

protected:
    ~EditorSourceTypeUpdater() = default;
};

} // namespace rocks
