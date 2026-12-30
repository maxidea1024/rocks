#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 디버그 노드가 그리는 곳이다(Docs/Design/ControlRig 9.11절). 자리는 rig의 원점 기준이다. 받는 쪽이
// World로 옮긴다.
//
// 인스턴스마다 하나이고, 그 인스턴스를 도는 스레드만 부른다. 받는 쪽은 모아 두었다가 게임
// 스레드에서 그린다. 받은 점과 글자는 부르는 동안만 유효하다.
//
// 사용 예:
//   struct LineCollector final : RigDebugOutput { ... };
//   RigExecuteInput input;
//   input.debug = &collector;
//   runner.Execute(event, input);
class RigDebugOutput {
public:
    // 이어진 점 둘씩 선 하나다. thickness는 cm이고, 0이면 화면에서 한 픽셀이다.
    virtual void DrawLines(Span<const Vec3d> points, const LinearColor& color,
                           double thickness) noexcept = 0;

    // size는 화면의 픽셀이다.
    virtual void DrawPoints(Span<const Vec3d> points, const LinearColor& color,
                            double size) noexcept = 0;

    // 화면이나 로그에 보일 글이다. node는 module의 프로그램의 노드 번호이고, 편집기는 소스 맵으로
    // 문서의 노드를 찾는다. module은 조립 rig의 모듈이 아니면 RigHierarchy::NoModule이다. 셋이 모두
    // 같은 앞 글을 바꾼다. 반복 안의 글이 마지막 차례만 남지 않고, 같은 rig를 쓰는 두 모듈의 글도
    // 따로 남는다.
    virtual void Print(uint32 module, uint32 node, uint32 iteration, StringView text) noexcept = 0;

protected:
    ~RigDebugOutput() noexcept = default;
};

} // namespace rocks
