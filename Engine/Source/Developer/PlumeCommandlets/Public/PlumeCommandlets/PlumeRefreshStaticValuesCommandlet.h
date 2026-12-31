#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

inline constexpr StringView PlumeRefreshStaticValuesName = "plume-refresh-static-values";

// plume-refresh-static-values <시스템 경로|AssetId>... [--apply] [--project=<dir>] [--wait=<초>]
//
// 시스템마다 쿠킹과 같은 길로 컴파일하고(PlumeSystemCookProcessor::Compile), 렌더러 저장 칸
// resolvedStaticEnabled를 컴파일 값과 견준다(PlumeRefreshRendererStaticValues —
// Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.4절). 다른 칸마다 표준
// 출력에 `<시스템>: slot <번호> renderer <번호>: resolvedStaticEnabled <전> -> <후>` 한 줄(값은
// true·false·empty)을 쓴다. --apply가 있으면 칸을 고치고 그 시스템을 저장한다(쓰기 잠금 — 저장
// 태그가 새 칸으로 다시 계산된다). 없으면 아무것도 바꾸지 않는다(잠금 없음). 끝에
// `plume-refresh-static-values: <수> values differ in <수> of <수> systems` 한 줄, --apply면
// `, saved <수> systems`를 붙인다. ue2plume 변환 뒤와 쿠킹 진단 PlumeRendererStaticValueStale·
// PlumeRendererStaticValueOutdated가 알릴 때 돌린다.
//
//   plume-refresh-static-values /Game/FX/Sparks /Game/FX/Smoke --apply
//
// context는 AssetCommandContext다. 종료 코드: 모두 성공 0, 컴파일·저장 실패 1(진단 줄
// `<명령>: <코드>: <시스템>: <설명>` — 나머지 시스템은 계속한다), 사용법 오류 2. 오류: 메모리
// 부족, 출력 실패.
ROCKS_PLUMECOMMANDLETS_API Result<int32>
RunPlumeRefreshStaticValuesCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
