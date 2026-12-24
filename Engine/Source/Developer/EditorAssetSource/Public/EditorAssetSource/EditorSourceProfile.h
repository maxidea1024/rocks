#pragma once

#include <AssetCooker/CookConfig.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <TargetProfiles/TargetProfile.h>

// 에디터 원천의 쿠킹 프로필·설정이다(Docs/Design/AssetSystem 22.4절 5 "SP-AS6 연결"·"AS5d 세부",
// EPS11). 원천은 호스트 프로필을 셸 렌더 장치 하나로 줄이고 렌더 경로 전체를 쿠킹한다. 같은 함수를
// 원천 Initialize와 시험(byte 대조용 직접 쿠킹)이 함께 쓴다.
namespace rocks {

// 원천 설정의 렌더 경로다(머티리얼 기본 완결 검사 MDS3이 두 경로를 다 본다 — 순서는
// CookSettings::renderPaths 주석의 한 순서). DeferredLayered는 프로젝트 설정이 쓸 때만 더한다 —
// 다층 표면 base pass의 컴파일은 쓰지 않는 프로젝트에 낭비다.
inline constexpr StringView EditorSourceRenderPaths[] = {"ForwardPlus", "Deferred"};
inline constexpr StringView EditorSourceLayeredRenderPaths[] = {"ForwardPlus", "Deferred",
                                                                "DeferredLayered"};

// host·settings를 복사해 원천 프로필·설정을 만든다. 실패하면 out 둘은 그대로다.
// - 장치 backend가 host graphicsBackends에 있으면 graphicsBackends = [장치],
//   previewGraphicsBackends = [], shaderFormats = {장치: deviceShaderFormats}이다.
// - previewGraphicsBackends에만 있으면 graphicsBackends와 그 형식은 그대로 두고
//   previewGraphicsBackends = [장치], shaderFormats[장치] = deviceShaderFormats이다(빠진 미리보기
//   backend의 형식 칸은 지운다).
// - outSettings.renderPaths는 EditorSourceRenderPaths(settings에 DeferredLayered가 있으면
//   EditorSourceLayeredRenderPaths)이고 나머지 칸은 settings 그대로다.
// - 프로필 id는 host id 그대로다(원천 루트 `EditorCooked/<host id>`).
//
// 예:
//   const StringView formats[] = {"SM6"};
//   TargetProfile profile(allocator);
//   CookSettings settings(allocator);
//   if (auto made = MakeEditorSourceProfile(host, cookSettings, "D3D12", formats, profile,
//                                           settings); !made) { ... }
//
// 인자: deviceBackend는 셸 렌더 장치의 backend 이름, deviceShaderFormats는 그 장치가 읽는 형식 id
// 목록(1개 이상)이다. out의 allocator로 복사본을 만든다.
// 오류: 장치 backend가 두 목록 어디에도 없음, 형식 목록이
// 빔·상한(CookedManifestMaxFormatsPerBackend) 초과, 형식 id 규칙 위반(IsValidShaderFormatId), 같은
// 형식 둘(남는 graphics backend 형식과 겹침 포함)은 InvalidArgument다. 할당 실패는 그 오류다.
ROCKS_EDITORASSETSOURCE_API Result<void>
MakeEditorSourceProfile(const TargetProfile& host, const CookSettings& settings,
                        StringView deviceBackend, Span<const StringView> deviceShaderFormats,
                        TargetProfile& outProfile, CookSettings& outSettings) noexcept;

} // namespace rocks
