// Sparks VS Code 확장 진입점(Docs/Design/SparksTools/08-VSCodeExtension.ko.md 12절): 언어 등록·문법은 manifest가, 서버 수명은
// ServerController가 맡고, 디버거는 debugging.ts다.

import * as vscode from "vscode";
import { registerDebugging } from "./debugging";
import { LevelScriptUriHandler } from "./levelScript";
import { ServerController } from "./serverController";

let controller: ServerController | undefined;

export async function activate(context: vscode.ExtensionContext): Promise<void> {
    const output = vscode.window.createOutputChannel("Sparks", { log: true });
    context.subscriptions.push(output);
    controller = new ServerController(context.globalStorageUri.fsPath, output);
    const active = controller;
    context.subscriptions.push(vscode.commands.registerCommand("sparks.restartServer", () => active.restart()));
    context.subscriptions.push(vscode.workspace.onDidChangeConfiguration((event) => {
        if (event.affectsConfiguration("sparks.server")) {
            void active.restart();
        }
    }));
    context.subscriptions.push(vscode.workspace.onDidChangeWorkspaceFolders(() => void active.restart()));
    registerDebugging(context, active);
    const levelScripts = new LevelScriptUriHandler(active, output, context.globalStorageUri.fsPath);
    context.subscriptions.push(levelScripts, vscode.window.registerUriHandler(levelScripts));
    // 넘겨받은 요청은 서버를 쓰므로 서버의 시작을 먼저 작업 줄에 넣는다.
    const started = active.restart();
    await levelScripts.start();
    await started;
}

export async function deactivate(): Promise<void> {
    const active = controller;
    controller = undefined;
    await active?.dispose();
}
