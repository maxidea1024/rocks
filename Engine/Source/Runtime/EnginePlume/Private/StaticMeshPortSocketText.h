#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// StaticMesh 포트 소켓 경고 글의 값이다(포트 근원 이름·메시 에셋·찾은 컴포넌트 — UE DI
// GetFullName·Mesh·Component 자리).
struct StaticMeshPortSocketText {
    StringView port;
    AssetId mesh;
    ObjectHandle component;
};

} // namespace rocks
