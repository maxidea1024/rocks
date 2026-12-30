#pragma once

#include "AssetDatabaseInternal.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ObjectGraph.h>

// EditorPackageSet 구현 파일(열기·저장 EditorPackageSet.cpp, 사본 EditorPackageCopy.cpp)이 함께
// 쓰는 도우미다(Docs/Design/AssetSystem 7.1절 15).
namespace rocks::editor_package_detail {

// 진단 하나를 채운다(Open 실패·경고 공통).
inline AssetDiagnostic EditorDiagnostic(AssetDiagnosticCode code, ErrorCode error, AssetId asset,
                                        uint32 section = 0) noexcept {
    AssetDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.error = error;
    diagnostic.asset = asset;
    diagnostic.section = section;
    return diagnostic;
}

// 진단을 받는 호출이 실패했을 때 진단을 마저 채운다: 호출이 진단을 채우지 않은 실패(sink·할당·IO —
// 진단 None)도 그 오류를 남기고, 에셋이 비었으면 이 패키지로 둔다.
inline Result<void> EditorComplete(AssetDiagnostic& diagnostic, ErrorCode error,
                                   AssetId asset) noexcept {
    if (diagnostic.error == ErrorCode::None) {
        diagnostic.code = AssetDiagnosticCode::None;
        diagnostic.error = error;
    }

    if (diagnostic.asset.IsNull()) {
        diagnostic.asset = asset;
    }

    return Result<void>::Failure(error);
}

// 실패를 out에 적고 error로 돌려준다.
template <class T>
Result<T> EditorFail(AssetDiagnostic* out, const AssetDiagnostic& diagnostic) noexcept {
    if (out != nullptr) {
        *out = diagnostic;
    }

    return Result<T>::Failure(diagnostic.error);
}

// 임시 파일 경로 "<target>.<guid>.tmp"를 temp에 둔다(5.5절 2 — 저장·사본 공용, 고아 정리가 같은
// 모양을 지운다). 오류: guid 발급 실패, 할당 실패.
inline Result<void> EditorMakeTempPath(StringView target, String& temp) noexcept {
    auto guid = TryNewGuid();
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    Result<void> step = temp.TryAssign(target);
    if (step) {
        step = temp.TryAppend(".");
    }

    if (step) {
        step = asset_database_detail::EditorAppendGuidText(temp, guid.Value());
    }

    if (step) {
        step = temp.TryAppend(asset_database_detail::EditorTempSuffix);
    }

    return step;
}

// 쓰기 대상 절대 경로(Content 아래 패키지·Saved 사본 — '/'가 있다)의 부모 디렉터리 길이다(마지막
// '/' 앞까지).
inline usize EditorParentBytes(StringView path) noexcept {
    usize slash = path.ByteCount();
    while (path.Data()[slash - 1] != '/') {
        --slash;
    }

    return slash - 1;
}

// 열린 패키지의 override 집합을 그래프 저장에 보이는 어댑터다(A5b — 저장 동안만 산다).
class PackageOverrides final : public GraphOverrides {
public:
    explicit PackageOverrides(const HashMap<ObjectHandle, OverrideSet>& map) noexcept : map_(map) {
    }

    const OverrideSet* Find(ObjectHandle object) const noexcept override {
        return map_.Find(object);
    }

private:
    const HashMap<ObjectHandle, OverrideSet>& map_;
};

} // namespace rocks::editor_package_detail

namespace rocks {

// 저장 판정의 결과다(교체 전 — 경로·쓰기 입력).
struct EditorPackageSet::SavePlan {
    explicit SavePlan(Allocator& allocator) noexcept
        : target(allocator), fileName(allocator), tags(allocator), extra(allocator),
          droppedReferences(allocator) {
    }

    // fileName의 마운트다(4.7절).
    AssetMount mount = AssetMount::Game;

    // 대상 절대 경로와 Content 상대 이름이다.
    String target;
    String fileName;
    Array<uint8> tags;
    Array<PackageDependencyEntry> extra;
    // null로 저장할 끊긴 참조의 기록이다(7.1절 33).
    Array<PackageUnresolvedImport> droppedReferences;
    uint64 startGeneration = 0;
    // 제자리 문구 재발급 목록이다(ReissueTextIds — 비면 평범한 저장, 쓰는 동안 산다).
    Span<const Guid> reissueTextIds{};
    // 재발급이 교체 직전에 닫을 때 남길 열린 id다(id 순 — 그 호출 전에 열려 있던 것, 쓰는 동안
    // 산다).
    Span<const AssetId> reissueOpenedBefore{};
};

} // namespace rocks
