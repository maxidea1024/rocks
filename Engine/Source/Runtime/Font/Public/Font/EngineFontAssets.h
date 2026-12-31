#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 엔진이 늘 쿠킹하는 글꼴 에셋이다(Docs/Design/Font 15.3절). engine-font-content 명령이 이 경로와
// id로 쓰고, Engine/Config/EngineContent.json5의 필수 목록에 같은 값이 있다.
namespace rocks {

// 게임의 기본 글꼴이다(UE /Engine/EngineFonts/Roboto).
inline constexpr StringView EngineFontPath = "/Engine/Fonts/Roboto";
inline constexpr AssetId EngineFontId{Guid{0x029e44bde6b646b3ull, 0x98276e9eeb8883bdull}};

// 텍스트 라이브러리의 자료다(TextLibraryData).
inline constexpr StringView TextLibraryDataPath = "/Engine/Fonts/TextLibraryData";
inline constexpr AssetId TextLibraryDataId{Guid{0x09834faac1da41b6ull, 0x97e4bbec1cad300dull}};

} // namespace rocks
