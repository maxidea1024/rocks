#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 배열 포트의 이름 글이다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.1·
// 9.13.2·9.13.4절 — UE 글자 그대로). class·서술·실행 객체·판 올림이 같은 글을 쓴다.
namespace rocks::plume_array_port {

// 함수 판이다(UE FFunctionVersion::LatestVersion = AddOptionalExecuteToSet).
inline constexpr uint32 FunctionVersion = 1;
inline constexpr StringView MemberPin = "Array interface";

inline constexpr StringView FloatType = "FloatArrayPort";
inline constexpr StringView Vector2Type = "Vector2ArrayPort";
inline constexpr StringView VectorType = "VectorArrayPort";
inline constexpr StringView PositionType = "PositionArrayPort";
inline constexpr StringView Vector4Type = "Vector4ArrayPort";
inline constexpr StringView ColorType = "ColorArrayPort";
inline constexpr StringView QuatType = "QuatArrayPort";
inline constexpr StringView MatrixType = "MatrixArrayPort";
inline constexpr StringView Int32Type = "Int32ArrayPort";
inline constexpr StringView UInt8Type = "UInt8ArrayPort";
inline constexpr StringView BoolType = "BoolArrayPort";
inline constexpr StringView IdType = "IdArrayPort";

inline constexpr StringView Length = "Length";
inline constexpr StringView IsValidIndex = "IsValidIndex";
inline constexpr StringView LastIndex = "LastIndex";
inline constexpr StringView Get = "Get";
inline constexpr StringView Clear = "Clear";
inline constexpr StringView Resize = "Resize";
inline constexpr StringView ResizeAndFill = "ResizeAndFill";
inline constexpr StringView SetArrayElem = "SetArrayElem";
inline constexpr StringView Add = "Add";
inline constexpr StringView RemoveLastElem = "RemoveLastElem";
inline constexpr StringView AtomicAdd = "AtomicAdd";
inline constexpr StringView AtomicMin = "AtomicMin";
inline constexpr StringView AtomicMax = "AtomicMax";

// GPU 서술이다(Docs/Design/Plume/08-Simulation/08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.1절). 열두
// class가 include 하나를 같이 쓴다. word: 0 원소 수, 1 첫 원소의 data 번호.
inline constexpr StringView GpuInclude = "/Engine/Private/Plume/Ports/PlumeArrayPort.rsh";
inline constexpr uint16 GpuWords = 2;

} // namespace rocks::plume_array_port
