// 디버거 등록이다(Docs/Design/SparksDebugger.ko.md 7절): 구성의 빈 자리를 채우고, 붙을 process를 고르고, 언어 서버와 같은
// 실행 파일을 `dap`으로 띄운다.

import * as path from "path";
import * as vscode from "vscode";
import { DebugProcess, listProcesses } from "./debugProcesses";
import { ServerController } from "./serverController";

const DebugType = "sparks";

const DefaultConfiguration: vscode.DebugConfiguration = { type: DebugType, request: "attach", name: "Sparks: Attach" };

interface ProcessItem extends vscode.QuickPickItem {
    readonly process: DebugProcess;
}

function folderPaths(): string[] {
    return (vscode.workspace.workspaceFolders ?? []).filter((folder) => folder.uri.scheme === "file").map((folder) => folder.uri.fsPath);
}

// 비었거나 없는 목록이면 fallback이다.
function filled(value: unknown, fallback: () => string[]): string[] {
    return Array.isArray(value) && value.length > 0 ? value as string[] : fallback();
}

// 설정의 schema 폴더다. 상대 경로는 언어 서버와 같이 첫 폴더에서 센다(구성의 workspaceFolders는 다를 수 있다).
function settingSchemas(): string[] {
    const folders = folderPaths();
    const schemas = vscode.workspace.getConfiguration("sparks").get<string[]>("server.schemas", []);
    return schemas.map((schema) => path.isAbsolute(schema) || folders.length === 0 ? schema : path.join(folders[0], schema));
}

function processItem(process: DebugProcess): ProcessItem {
    const name = process.project || process.kind || "Unknown program";
    const kind = process.project && process.kind ? `${process.kind}, ` : "";
    return { label: name, description: `${kind}process ${process.process}`, detail: process.problem, process };
}

// 붙을 process를 사람이 고른다. 고르지 않으면 undefined다.
async function pickProcess(list: DebugProcess[]): Promise<number | undefined> {
    // 붙을 수 있는 것을 앞에 둔다.
    const items = list.map(processItem).sort((left, right) =>
        Number(left.detail !== undefined) - Number(right.detail !== undefined) || left.label.localeCompare(right.label));
    const picked = await vscode.window.showQuickPick(items, { placeHolder: "Choose the program to debug", matchOnDescription: true });
    return picked?.process.process;
}

// 고를 것이 하나뿐이면 묻지 않는다. 붙을 것이 없으면 까닭을 알리고 undefined다.
async function chooseProcess(controller: ServerController, always: boolean): Promise<number | undefined> {
    const list = await listProcesses(await controller.debugAdapter());
    const usable = list.filter((process) => process.problem === undefined);
    if (usable.length === 1 && !always) {
        return usable[0].process;
    }

    if (list.length > 0) {
        return pickProcess(list);
    }

    void vscode.window.showErrorMessage(
        "No running program accepts the Sparks debugger. Start Rocks Strata, or a game with '--set=script.debug=true'.");
    return undefined;
}

class ConfigurationProvider implements vscode.DebugConfigurationProvider {
    constructor(private readonly controller: ServerController) {}

    provideDebugConfigurations(): vscode.DebugConfiguration[] {
        return [{ ...DefaultConfiguration }];
    }

    // launch.json 없이 F5를 누르면 빈 구성이 온다.
    resolveDebugConfiguration(_: vscode.WorkspaceFolder | undefined, configuration: vscode.DebugConfiguration): vscode.DebugConfiguration {
        return configuration.type || configuration.request || configuration.name ? configuration : { ...DefaultConfiguration };
    }

    async resolveDebugConfigurationWithSubstitutedVariables(_: vscode.WorkspaceFolder | undefined,
        configuration: vscode.DebugConfiguration): Promise<vscode.DebugConfiguration | undefined> {
        const resolved = { ...configuration };
        // 명령 변수(`${command:PickProcess}`)는 언제나 글자를 준다.
        if (typeof resolved.processId === "string") {
            const id = Number(resolved.processId);
            if (!Number.isInteger(id) || id <= 0) {
                void vscode.window.showErrorMessage(`'${resolved.processId}' is not a process number.`);
                return undefined;
            }

            resolved.processId = id;
        }

        resolved.workspaceFolders = filled(resolved.workspaceFolders, folderPaths);
        resolved.schemas = filled(resolved.schemas, settingSchemas);
        if (resolved.workspaceFolders.length === 0) {
            void vscode.window.showErrorMessage("Open the folder of the Sparks sources before debugging.");
            return undefined;
        }

        if (!resolved.processId && !resolved.allProcesses) {
            try {
                resolved.processId = await chooseProcess(this.controller, false);
            } catch (error) {
                void vscode.window.showErrorMessage((error as Error).message);
            }

            if (resolved.processId === undefined) {
                return undefined;
            }
        }

        return resolved;
    }
}

class AdapterFactory implements vscode.DebugAdapterDescriptorFactory {
    constructor(private readonly controller: ServerController) {}

    async createDebugAdapterDescriptor(): Promise<vscode.DebugAdapterDescriptor> {
        const folders = folderPaths();
        return new vscode.DebugAdapterExecutable(await this.controller.debugAdapter(), ["dap"], folders.length > 0 ? { cwd: folders[0] } : {});
    }
}

export function registerDebugging(context: vscode.ExtensionContext, controller: ServerController): void {
    context.subscriptions.push(vscode.debug.registerDebugConfigurationProvider(DebugType, new ConfigurationProvider(controller)));
    context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory(DebugType, new AdapterFactory(controller)));
    context.subscriptions.push(vscode.commands.registerCommand("sparks.pickProcess", async () => {
        // 구성이 고르기를 부탁했으므로 하나여도 보인다. 글자가 아니면 VS Code가 변수를 채우지 못한다.
        const id = await chooseProcess(controller, true);
        return id === undefined ? undefined : String(id);
    }));
}
