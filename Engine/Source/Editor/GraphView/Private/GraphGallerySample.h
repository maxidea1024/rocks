#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphMutatorModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

#include "GraphGallerySchema.h"

namespace rocks::editor {

// 부품 갤러리 "Node Graph" 쪽의 표본이다(Docs/Design/NodeGraph 11.4절 NG5b3). 자기 NamePool(문서
// Name과 등록표가 같은 pool)·등록표(도메인 "Gallery" — 핀 타입 Float·Vector·흐름, 노드 Constant·
// Add·Multiply·Clamp(통과 핀)·Output·Sequence)·문서·배치·id 원천·시각 등록표·진단을 쥐고
// GraphMutatorModel로 연다. 문서는 계산 줄, 흐름 줄, 비활성 노드(통과 핀 하나), 고급 핀, 말풍선,
// 진단(오류·경고 하나씩), 자리 노드(등록되지 않은 종류)·고아 핀을 담는다. 복사·붙여넣기용으로
// 리플렉션 Registry(속성 struct를 등록하지 않는다 — 레코드 값은 base64)와 조각 JSON 문맥도 쥔다
// (Docs/Design/NodeGraph 11.4.8절 NG5f1).
//
// 사용 예:
//   GraphGallerySample sample(allocator, lease);
//   if (auto ready = sample.Initialize(); !ready) { return ready; }
//   canvas->SetVisuals(sample.Visuals());
//   (void)canvas->SetModel(sample.Model());
//   (void)canvas->SetDiagnostics(sample.Diagnostics());
//
// 수명: 모델을 쓰는 캔버스는 이 표본보다 먼저 모델을 놓아야 한다(모델이 문서·등록표를 참조한다).
// 소유 스레드 전용이다.
class GraphGallerySample {
public:
    // lease는 노드 종류 등록의 모듈 수명 표지다(모듈 Startup context.Lease() 사본).
    GraphGallerySample(Allocator& allocator, ModuleLease lease) noexcept;
    ~GraphGallerySample() noexcept;

    GraphGallerySample(const GraphGallerySample&) = delete;
    GraphGallerySample& operator=(const GraphGallerySample&) = delete;

    // 등록표·문서·모델을 세운다. 한 번만 부른다(AlreadyExists). 오류: 이름·등록·불변식 오류,
    // 할당 실패.
    Result<void> Initialize() noexcept;

    const SharedPtr<GraphMutatorModel>& Model() const noexcept {
        return model_;
    }

    const SharedPtr<const GraphVisualRegistry>& Visuals() const noexcept {
        return visuals_;
    }

    Span<const nodegraph::GraphDiagnostic> Diagnostics() const noexcept {
        return diagnostics_.View();
    }

    // 조각 JSON 문맥이다(Initialize 뒤 — 캔버스 SetClipboard에 준다, 표본 수명).
    nodegraph::GraphTextContext* TextContext() noexcept {
        return text_.Get();
    }

    // 문서 에셋 id다(붙여넣기 대상·조각 출처).
    Guid Asset() const noexcept;

    // 주 그래프의 노드·간선 수다(만들 때 — 자가 검사 기준).
    usize NodeCount() const noexcept {
        return nodeCount_;
    }

    usize EdgeCount() const noexcept {
        return edgeCount_;
    }

    usize CommentCount() const noexcept {
        return commentCount_;
    }

    // 갤러리가 처음 선택해 보이는 노드다(Multiply — 선택 그림 표본).
    Guid SelectedNode() const noexcept;
    // 갤러리 self-test가 핀 문맥 메뉴를 여는 핀이다(ConstantB Value 출력 — 연결 셋).
    GraphPinRef MenuPin() const noexcept;

private:
    // 등록과 문서가 함께 쓰는 이름이다(한 번 intern — 두 쪽이 어긋나지 않게).
    struct Keys {
        Name value;
        Name a;
        Name b;
        Name result;
        Name scale;
        Name in;
        Name out;
        Name max;
        Name color;
        Name bias;
        Name legacyInput;
        Name thenFirst;
        Name thenSecond;
        Name constantType;
        Name addType;
        Name multiplyType;
        Name clampType;
        Name outputType;
        Name sequenceType;
        Name legacyType;
    };

    Result<void> InternKeys() noexcept;
    Result<void> RegisterTypes() noexcept;
    Result<void> BuildDocument() noexcept;
    Result<void> BuildVisuals() noexcept;
    Result<void> BuildTextContext() noexcept;
    Name Intern(StringView text, Result<void>& status) noexcept;

    Allocator& allocator_;
    ModuleLease lease_;
    NamePool names_;
    GraphGallerySchema schema_;
    Keys keys_;
    nodegraph::NodeTypeRegistry registry_;
    nodegraph::GraphDocument document_;
    nodegraph::GraphDocumentLayout layout_;
    nodegraph::SeededGraphIdSource ids_;
    SharedPtr<const GraphVisualRegistry> visuals_;
    Array<nodegraph::GraphDiagnostic> diagnostics_;
    SharedPtr<GraphMutatorModel> model_;
    // 리플렉션 Registry와 조각 JSON 문맥이다(names_ 뒤에 만들고 먼저 부순다 — 소멸자가 Shutdown).
    UniquePtr<TypeRegistry> types_;
    UniquePtr<ObjectRegistry> objects_;
    UniquePtr<nodegraph::GraphTextContext> text_;
    usize nodeCount_ = 0;
    usize edgeCount_ = 0;
    usize commentCount_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::editor
