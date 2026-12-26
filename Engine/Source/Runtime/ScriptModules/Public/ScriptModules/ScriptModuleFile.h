#pragma once

#include <Base/Types.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptModules/ScriptModulePackage.h>
#include <ScriptModules/ScriptModuleTrust.h>

namespace rocks {

// 연 외부 모듈 파일이다.
struct OpenedScriptModule {
    UniquePtr<ScriptModulePackage> package;
    // 서명한 키의 권한이다. 서명이 없으면 None이다.
    ScriptPermissions permissions = ScriptPermissions::None;
    // 봉투의 판 번호다. 서명이 없으면 0이다.
    uint64 contentVersion = 0;
    bool isSigned = false;
};

// 외부 모듈 파일의 byte를 열어 name 모듈의 꾸러미를
// 돌려준다(Docs/Design/SparksRelease.ko.md 7.3절의 봉투·꾸러미·이름 단계). 앞 4 byte가 `RSMD`면
// 서명한 봉투(`.rsmd`), `SPMD`면 서명 없는 꾸러미
// (`.sparkmod`)다. 봉투는 언제나 검증한다: 검증에 실패한 봉투를 서명 없는 꾸러미로 읽지 않는다.
// 아무것도 등록하거나 실행하지 않는다.
//
// access는 이 실행 파일이 받는 모듈이다(build::CurrentScriptPolicy().externalModules). trust는 신뢰
// 정보이고, 없으면 null이다. 부른 뒤 bytes는 놓아도 된다. 어느 스레드에서 불러도 된다.
//
// 실패(reason에 영어 한 줄):
//   - access가 None이거나 서명 없는 꾸러미를 받지 않으면 PermissionDenied.
//   - 이름이 규칙에 어긋나거나, 서명한 파일인데 trust가 없거나 잘못됐으면 InvalidArgument.
//   - 두 형식이 아니면 CorruptData. 봉투 검증 실패는 VerifyScriptModuleEnvelope, 꾸러미 읽기 실패는
//     ScriptModulePackage::Read의 오류.
//   - 꾸러미의 이름이 name이 아니면 InvalidArgument.
//
// 사용 예:
//   auto opened = OpenScriptModuleFile("Racing", bytes.View(),
//                                      build::CurrentScriptPolicy().externalModules, &trust,
//                                      reason);
//   if (!opened) { /* reason을 보여 준다 */ }
ROCKS_SCRIPTMODULES_API Result<OpenedScriptModule>
OpenScriptModuleFile(StringView name, Span<const uint8> bytes, build::ExternalScriptAccess access,
                     const ScriptModuleTrust* trust, StringBuilderBase& reason) noexcept;

} // namespace rocks
