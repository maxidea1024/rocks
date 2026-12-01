#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui::gallery {

// Outliner 형식 열의 클래스 이름과 아이콘이다(Docs/Design/UiToolkit 26.11절 — 이름은 엔진에 있는
// Rocks 액터 클래스, World·Folder는 UE 형식 열 문구). 아이콘 색은 테마 칸이다.
struct OutlinerActorClass {
    StringView name;
    VectorImageKey icon;
    ThemeSlot tint;
};

namespace outliner_classes {

// 폴더·World는 엔진 공용 아이콘, 액터 종류는 데모 아이콘이다(26.13 D3).
inline constexpr OutlinerActorClass World{"World", VectorImageKey::FromPath("Outliner/World"),
                                          ThemeSlot::AccentBlue};
inline constexpr OutlinerActorClass Folder{"Folder", VectorImageKey::FromPath("Common/Folder"),
                                           ThemeSlot::AccentFolder};
inline constexpr OutlinerActorClass StaticMeshActor{
    "StaticMeshActor", VectorImageKey::FromPath("Outliner/Mesh"), ThemeSlot::AccentBlue};
inline constexpr OutlinerActorClass DirectionalLight{
    "DirectionalLight", VectorImageKey::FromPath("Outliner/Light"), ThemeSlot::AccentYellow};
inline constexpr OutlinerActorClass SkyLight{"SkyLight", VectorImageKey::FromPath("Outliner/Light"),
                                             ThemeSlot::AccentYellow};
inline constexpr OutlinerActorClass PointLight{
    "PointLight", VectorImageKey::FromPath("Outliner/Light"), ThemeSlot::AccentYellow};
inline constexpr OutlinerActorClass HeightFog{
    "HeightFog", VectorImageKey::FromPath("Outliner/Light"), ThemeSlot::AccentPurple};
inline constexpr OutlinerActorClass PlayerStart{
    "PlayerStart", VectorImageKey::FromPath("Outliner/PlayerStart"), ThemeSlot::AccentGreen};
inline constexpr OutlinerActorClass DecalActor{
    "DecalActor", VectorImageKey::FromPath("Outliner/Mesh"), ThemeSlot::AccentPurple};

} // namespace outliner_classes

} // namespace rocks::ui::gallery
