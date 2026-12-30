#pragma once

#include "StaticMeshOverlay.h"

#include <Core/Math/Color.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 소켓 이름의 색이다(UE FColor(255, 196, 196) — 선형 값).
inline constexpr LinearColor StaticMeshSocketNameColor{1.0f, 0.552011f, 0.552011f, 1.0f};

// Show 메뉴의 항목과 화면의 경고가 함께 쓰는 보기 이름이다(UE StaticMeshEditorActions.cpp).
inline constexpr TextLiteral StaticMeshSocketsText =
    Loc("StaticMeshEditor.Views.Sockets", "Sockets");
inline constexpr TextLiteral StaticMeshVerticesText =
    Loc("StaticMeshEditor.Views.Vertices", "Vertices");
inline constexpr TextLiteral StaticMeshNormalsText =
    Loc("StaticMeshEditor.Views.Normals", "Normals");
inline constexpr TextLiteral StaticMeshTangentsText =
    Loc("StaticMeshEditor.Views.Tangents", "Tangents");
inline constexpr TextLiteral StaticMeshBinormalsText =
    Loc("StaticMeshEditor.Views.Binormals", "Binormals");
inline constexpr TextLiteral StaticMeshSimpleCollisionText =
    Loc("StaticMeshEditor.Views.SimpleCollision", "Simple Collision");
inline constexpr TextLiteral StaticMeshComplexCollisionText =
    Loc("StaticMeshEditor.Views.ComplexCollision", "Complex Collision");

// 화면의 경고에 쓰는 이름이다.
Text StaticMeshLayerName(StaticMeshLayer layer) noexcept;

} // namespace rocks::editor
