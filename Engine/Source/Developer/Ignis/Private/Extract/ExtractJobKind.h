#pragma once

#include <Base/Types.h>

namespace rocks::bake_extract {

// 추출이 게임 스레드에서 하는 일의 종류다(Docs/Design/Ignis 14.20.9절 IG-V6a의 표). 어느 일이
// 프레임을 오래 막았는지 알리는 데만 쓴다.
enum class ExtractJobKind : uint8 {
    // 설정, Level 목록, 쿠킹 목록처럼 추출마다 한 번 하는 일이다.
    Setup,
    // World 순회: 컴포넌트를 모으는 일과 그 값을 읽는 일이다.
    ListComponents,
    ReadComponent,
    // 저장한 인스턴스를 구간으로 나눠 읽는 일이다.
    ReadSavedInstances,
    ReadMesh,
    ReadBentMesh,
    // 광원과 하늘의 텍스처다.
    ReadTexture,
    TranslateMaterial,
    CheckMaterialTexture,
    // 표면이 읽는 텍스처의 bulk 자리다.
    ReadSurfaceTexture,
    // 셀에 나눌 라이트맵의 묶음이다.
    AssignAtlasGroups,
    MakeEntityRef,
    // 저장된 자료가 최신인지 보는 일이다.
    CheckCurrent,
    // 일들이 연 패키지를 닫는 일이다.
    ClosePackages
};

} // namespace rocks::bake_extract
