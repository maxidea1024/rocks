#pragma once

#include "CoreMinimal.h"

class FRocksJsonWriter;
class FRocksPropertyDumper;
class URigHierarchy;
struct FRigBaseElement;
struct FRigControlElement;
struct FRigElementKey;
struct FRocksExportDiagnostic;

// Control Rig의 요소를 쓴다(UnrealExchange 27.3절 elements, 27.4절). 순서는 계층의 차례다. 자리와 값은 처음 자세(Initial)의
// 것이다. 임시 컨트롤은 뺀다. 요소에 붙은 구성품(FRigBaseComponent)은 옮기지 않고 알린다.
class FRocksRigHierarchyWriter
{
public:
	FRocksRigHierarchyWriter(FRocksPropertyDumper& InDumper, TArray<FRocksExportDiagnostic>& InDiagnostics);

	// 요소의 배열 하나를 쓴다.
	void Write(URigHierarchy& Hierarchy, FRocksJsonWriter& Writer);

	// 요소의 키 하나를 { "type", "name" }으로 쓴다(모듈의 연결도 쓴다).
	static void WriteKey(const FRigElementKey& Key, FRocksJsonWriter& Writer);

private:
	void WriteElement(URigHierarchy& Hierarchy, const FRigBaseElement& Element, FRocksJsonWriter& Writer);
	void WriteParents(const URigHierarchy& Hierarchy, const FRigBaseElement& Element, FRocksJsonWriter& Writer);
	void WriteControl(URigHierarchy& Hierarchy, FRigControlElement& Control, FRocksJsonWriter& Writer);
	void WriteMetadata(const URigHierarchy& Hierarchy, const FRigBaseElement& Element, FRocksJsonWriter& Writer);

	FRocksPropertyDumper& Dumper;
	TArray<FRocksExportDiagnostic>& Diagnostics;
};
