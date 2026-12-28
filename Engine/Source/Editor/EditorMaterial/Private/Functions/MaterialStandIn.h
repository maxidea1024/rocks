#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 그대로는 번역할 수 없는 에셋(함수, 함수 인스턴스)을 대신 번역할 임시 객체다(Docs/Design/
// MaterialEditor 15.6·15.7절). 진단과 노드 그림은 어느 것인지 가리지 않고 이것으로 읽는다.
//
// 사용 예:
//   auto translated = standIn.Refresh();
//   if (translated) { ... translated.Value()를 번역하고 standIn.Function()의 출력을 본다 ... }
//
// 수명: 쓰는 쪽보다 오래 산다. 소유 스레드 전용이다.
class MaterialStandIn {
public:
    // 지금 값으로 다시 채우고 번역할 Material이나 MaterialInstance를 준다. 다음 Refresh가 내용을
    // 바꾸므로 그 전에 빌림을 놓는다. 오류: 앞에서 준 객체를 아직 빌리고 있음 Busy, 에셋을 읽지
    // 못함, 할당 실패.
    virtual Result<ObjectHandle> Refresh() noexcept = 0;

    // 번역할 그래프를 가진 함수(MaterialFunction)다. 마지막 Refresh가 읽은 판이고, 그 함수가
    // 적용·저장되면 사라질 수 있으므로 Refresh 바로 뒤에만 쓴다. 없으면 null이다.
    virtual ObjectHandle Function() const noexcept = 0;

    // Function의 에셋이다(없으면 null id). 번역한 노드는 이 에셋의 것이다.
    virtual AssetId FunctionAsset() const noexcept = 0;

protected:
    ~MaterialStandIn() = default;
};

} // namespace rocks::editor
