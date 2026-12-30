#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialDiagnosis.h"

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

class MaterialFunctionInstanceStandIn;

// 인스턴스가 쓰는 셰이더의 오류다(Docs/Design/MaterialEditor 15.5c절). 셰이더를 따로 갖는
// 인스턴스면 자기 것이고, 아니면 물려받은 조상의 것이다. 소유 스레드 전용이다.
//
// 사용 예(인스턴스 창, 프레임마다):
//   if (!editing.IsDragging() && errors.HasWork(editing.Revision())) {
//       if (errors.Update(editing.Revision())) { Show(errors); }
//   }
//
// 수명: Sources가 가리키는 것보다 먼저 부순다.
class MaterialInstanceErrors final {
public:
    // sources.material은 MaterialInstance다. standIn이 있으면 함수 인스턴스의 오류를
    // 본다(sources.standIn은 그 임시 객체다).
    MaterialInstanceErrors(Allocator& allocator, const MaterialDiagnosis::Sources& sources,
                           MaterialFunctionInstanceStandIn* standIn = nullptr) noexcept;
    ~MaterialInstanceErrors() noexcept;

    MaterialInstanceErrors(const MaterialInstanceErrors&) = delete;
    MaterialInstanceErrors& operator=(const MaterialInstanceErrors&) = delete;

    // revision(MaterialInstanceEditing::Revision)의 값을 아직 보지 않았거나 셰이더 컴파일이 또
    // 끝났는가다.
    bool HasWork(uint64 revision) const noexcept;

    // 다시 본다. 보일 것이 바뀌었으면 참이다. 부모를 읽지 못하면 오류가 없는 것으로 본다(미리보기가
    // 따로 알린다). 객체가 잠겨 지금 읽을 수 없으면 앞의 것을 두고, HasWork는 계속 참이다.
    bool Update(uint64 revision) noexcept;

    usize Count() const noexcept {
        return count_;
    }

    // 첫 오류의 "노드: 글"이다(없으면 비었다).
    StringView First() const noexcept {
        return first_.View();
    }

    // 이 인스턴스가 따로 갖는 셰이더 가운데 컴파일해 둔 수다. 물려받은 셰이더는 세지 않는다(UE).
    uint32 ShaderCount() const noexcept {
        return shaderCount_;
    }

    // Owner를 읽었는가다. 거짓이면 누구의 셰이더인지 모른다.
    bool IsOwnerKnown() const noexcept {
        return isOwnerKnown_;
    }

    // 오류가 난 셰이더를 가진 조상이다. 이 인스턴스의 셰이더면 null이다.
    AssetId Owner() const noexcept {
        return owner_;
    }

    TypeId OwnerType() const noexcept {
        return ownerType_;
    }

private:
    Result<void> Read() noexcept;
    // 셰이더를 가진 에셋을 찾는다.
    Result<void> FindOwner() noexcept;
    // 함수 인스턴스는 임시 객체에서 찾아 진짜 에셋으로 옮긴다.
    Result<void> FindFunctionOwner() noexcept;
    // 부모를 읽을 수 있는가다. 읽지 못한 까닭은 미리보기가 알린다.
    bool HasReadableParent() const noexcept;

    Allocator& allocator_;
    MaterialDiagnosis::Sources sources_;
    MaterialFunctionInstanceStandIn* standIn_ = nullptr;
    MaterialDiagnosis diagnosis_;
    // 마지막으로 본 값이다(0이면 아직이다).
    uint64 seenRevision_ = 0;
    usize count_ = 0;
    uint32 shaderCount_ = 0;
    bool isOwnerKnown_ = false;
    String first_;
    AssetId owner_{};
    TypeId ownerType_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
