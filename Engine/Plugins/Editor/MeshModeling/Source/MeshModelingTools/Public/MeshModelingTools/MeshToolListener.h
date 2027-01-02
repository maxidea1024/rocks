#pragma once

#include <Core/Text/StringView.h>
#include <MeshModelingTools/MeshToolEnd.h>

namespace rocks::editor {

class MeshToolSession;

// 메시 도구 세션의 관찰자다(Docs/Design/MeshModeling 2.2절). Toolbox와 viewport의 덮개가 쓴다.
// 필요한 것만 덮어쓴다. 알림 안에서 부른 MeshToolSession::Start와 End는 알림이 끝난 뒤에 한다.
// 알림 안에서 관찰자를 떼어도 된다.
//
// 수명: MeshToolSession::RemoveListener까지 산다.
class MeshToolListener {
public:
    // 도구가 켜졌다(MeshToolSession::ActiveId).
    virtual void OnToolStarted(MeshToolSession& session) noexcept {
        (void)session;
    }
    // 도구가 끝났고 도구와 설정 객체는 이미 없다. id는 이 알림 동안만 유효하다.
    virtual void OnToolEnded(MeshToolSession& session, StringView id, MeshToolEnd end) noexcept {
        (void)session;
        (void)id;
        (void)end;
    }
    // 켜진 도구의 설정이 바뀌었다.
    virtual void OnToolSettingsChanged(MeshToolSession& session) noexcept {
        (void)session;
    }
    // 등록된 도구가 바뀌었다. 놓인 도구의 이름과 아이콘을 여기서 바로 버린다.
    virtual void OnToolListChanged(MeshToolSession& session) noexcept {
        (void)session;
    }

protected:
    ~MeshToolListener() = default;
};

} // namespace rocks::editor
