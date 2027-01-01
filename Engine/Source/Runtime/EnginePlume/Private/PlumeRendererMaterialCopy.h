#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeRendererKind.h>
#include <EnginePlume/PlumeRendererMaterialSettings.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeSimUserParameter.h>

namespace rocks {

class NamePool;
class PlumeDataSetLayout;
struct PlumeRendererMaterialParameters;

// 렌더러의 머티리얼 설정을 복사한다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.6절 "PU6c4 구현 모양", 10.21-Pu7eRenderConnection.ko.md 10.21.2절 — Sprite·Ribbon·Mesh
// 공용). material은 렌더러 material(Mesh는 null), userBinding은 materialUserParamBinding
// 이름(Mesh는 None), parameters는 렌더러 materialParameters다. kind는 경고 문구의 종류 이름이다.
// 덮어쓰기 항목은 UE 차례(binding → scalar → vector → texture)다. 지원하지 않는 binding 타입·하위
// 값 binding·User가 아닌 객체 binding은 항목을 빼고 binding마다 Warning 한 번(PUD437), static bool
// 목록이 비지 않았으면 Warning 한 번이다(PUD438). emitterName은 "Emitter." 별명을 풀 이미터 고유
// 이름, label은 경고에 쓰는 렌더러 이름이다. 앞 내용을 지운다. 오류: OutOfMemory, names.Acquire
// 오류.
Result<void> PlumeCopyRendererMaterial(PlumeRendererKind kind, ObjectHandle material,
                                       Name userBinding,
                                       const PlumeRendererMaterialParameters& parameters,
                                       StringView emitterName, StringView label, NamePool& names,
                                       PlumeRendererMaterialSettings& out) noexcept;

// 사본의 binding 목록으로 리더 셋(User 머티리얼·수 binding·텍스처 binding)을 만든다.
// instanceLayout은 시스템 인스턴스 layout, users는 시스템 User 선언이다. 오류: OutOfMemory, 엔진
// 타입 등록 오류.
Result<void> PlumeBuildRendererMaterialReaders(const PlumeDataSetLayout& instanceLayout,
                                               Span<const PlumeSimUserParameter> users,
                                               StringView label,
                                               PlumeRendererMaterialSettings& settings) noexcept;

} // namespace rocks
