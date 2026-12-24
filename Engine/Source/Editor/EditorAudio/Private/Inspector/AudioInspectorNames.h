#pragma once

#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 재생 테이블에 보일 이름을 찾는다. 새 재생이 나타날 때 한 번씩만 부른다. 모르면 out을 비워 둔다.
class AudioInspectorNames {
public:
    virtual void AssetName(AssetId asset, String& out) noexcept = 0;
    // component가 붙은 Actor의 이름과 컴포넌트의 이름이다.
    virtual void OwnerNames(ObjectHandle component, String& actor, String& name) noexcept = 0;

protected:
    ~AudioInspectorNames() = default;
};

} // namespace rocks::editor
