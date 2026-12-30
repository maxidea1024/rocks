#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 스크립트 그래프 노드 종류다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.2·6.11.3절).
// 종류 이름은 "Plume.<이름>"이다(PlumeNodeTypeName).
//
// 사용 예:
//   auto type = names.TryIntern(PlumeNodeTypeName(PlumeNodeKind::MapGet));  // "Plume.MapGet"
namespace rocks {

// NodeGraph 도메인 이름이다.
inline constexpr StringView PlumeSchemaDomainName = "Plume";

enum class PlumeNodeKind : uint8 {
    Input,
    Output,
    MapGet,
    MapSet,
    MapFor,
    Call,
    Assignment,
    Op,
    CustomCode,
    StaticSwitch,
    Select,
    If,
    UsageSelect,
    TargetSelect,
    Convert,
    AutoConvert,
    OutputTag,
    ReadEvent,
    WriteEvent,
    EmitterRef
};

// 종류 수다.
inline constexpr uint32 PlumeNodeKindCount = 20;

// 종류 이름("Plume.Input"…)이다. 범위 밖이면 빈 문자열이다. 정적 data다.
ROCKS_PLUMESCHEMA_API StringView PlumeNodeTypeName(PlumeNodeKind kind) noexcept;

} // namespace rocks
