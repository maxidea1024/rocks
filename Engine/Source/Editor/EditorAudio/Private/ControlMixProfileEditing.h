#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

namespace config {
class ConfigContext;
} // namespace config

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 편집기 창이 연 컨트롤 믹스다. 창이 닫힐 때까지 산다.
struct ControlMixEditTarget {
    EditorPackageSet* packages = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    ObjectHandle mix{};
};

// 믹스 에셋의 지금 단계(저장하지 않은 편집 포함)를 에디터의 사용자 층에 프로필로 저장한다
// (Docs/Design/AudioSystem 3.65.3절 — UE USoundControlBusMix::SaveMixToProfile). 버스가 없는 단계는
// 뺀다. 오류: 믹스가 아님 TypeMismatch, 스냅숏 만들기의 오류, StoreControlMixProfile의 오류.
Result<void> SaveMixToProfile(config::ConfigContext& settings, const ControlMixEditTarget& target,
                              uint32 index, Allocator& allocator) noexcept;

// 믹스의 단계를 프로필의 단계로 바꾼다. 되돌리기 한 번으로 돌아간다(UE LoadMixFromProfile).
// 반환값은 버스 에셋을 찾지 못해 뺀 단계 수다.
//
// 사용 예:
//   auto skipped = LoadMixFromProfile(settings, target, 0, allocator);
//   if (skipped) { (void)mixes.Activate(mixId); }
//
// 오류: 프로필이 없음 NotFound, 저장된 값이 잘못됨(음수 시간·같은 버스 둘) InvalidArgument, 단계가
// 너무 많음 CapacityExceeded, 읽기 전용 믹스 PermissionDenied, 편집 명령의 오류.
Result<uint32> LoadMixFromProfile(const config::ConfigContext& settings,
                                  const ControlMixEditTarget& target, uint32 index,
                                  Allocator& allocator) noexcept;

} // namespace rocks::editor
